/* The run's log file (runlog.h). */

#include "runlog.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

static int logFile = -1;
static off_t logSize;  /* the file's size */
static off_t logHead;  /* the end of its start, kept when it is trimmed */
static int logHeadLines;

void processSuffix(char* out, size_t size) {
    out[0] = '\0';
    char name[256];
    int fd = open("/proc/self/cmdline", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    ssize_t n = read(fd, name, sizeof name - 1);
    close(fd);
    if (n <= 0) return;
    name[n] = '\0';
    const char* colon = strchr(name, ':');
    if (colon == NULL) return;
    size_t k = 0;
    for (const char* c = colon + 1; *c != '\0' && k + 1 < size; c++) {
        if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '_' ||
            *c == '.') {
            out[k++] = *c;
        }
    }
    out[k] = '\0';
}

void runLogClose(void) {
    if (logFile >= 0) close(logFile);
    logFile = -1;
}

void runLogOpen(const char* folder) {
    char suffix[40], last[1024], previous[1024];
    if (folder == NULL) return;
    processSuffix(suffix, sizeof suffix);
    const char* dash = suffix[0] != '\0' ? "-" : "";
    if (snprintf(last, sizeof last, "%s/last-run%s%s.log", folder, dash, suffix) >= (int)sizeof last ||
        snprintf(previous, sizeof previous, "%s/previous-run%s%s.log", folder, dash, suffix) >= (int)sizeof previous) {
        return;
    }
    rename(last, previous); /* none at the first start */
    logFile = open(last, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600); /* read back by trimLog */
    if (logFile < 0) return;
    char when[32] = "?", header[160];
    time_t now = time(NULL);
    struct tm utc;
    if (gmtime_r(&now, &utc) != NULL) strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S UTC", &utc);
    int n = snprintf(header, sizeof header, "xenogears log: process %d%s%s%s, started %s\n", (int)getpid(),
                     suffix[0] != '\0' ? " (" : "", suffix, suffix[0] != '\0' ? ")" : "", when);
    if (n <= 0 || n >= (int)sizeof header || write(logFile, header, (size_t)n) != n) {
        runLogClose();
        return;
    }
    logSize = logHead = n;
    logHeadLines = 0;
}

/* At LOG_CAP: the start, a line that says lines were left out, then the newest LOG_KEEP bytes
 * from their first whole line on. */
static void trimLog(void) {
    static const char mark[] = "[... lines left out: this file keeps the start of the run and its newest lines ...]\n";
    off_t from = logSize - LOG_KEEP > logHead ? logSize - LOG_KEEP : logHead;
    size_t want = (size_t)(logSize - from);
    char* keep = malloc(want > 0 ? want : 1);
    if (keep == NULL || pread(logFile, keep, want, from) != (ssize_t)want) {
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
    off_t end = logHead + (off_t)(sizeof mark - 1) + (off_t)rest;
    if (pwrite(logFile, mark, sizeof mark - 1, logHead) != (ssize_t)(sizeof mark - 1) ||
        pwrite(logFile, keep + skip, rest, logHead + (off_t)(sizeof mark - 1)) != (ssize_t)rest ||
        ftruncate(logFile, end) != 0 || lseek(logFile, end, SEEK_SET) != end) {
        free(keep);
        runLogClose();
        return;
    }
    free(keep);
    logSize = end;
}

void runLogLine(const char* line, size_t len) {
    if (logFile < 0) return;
    if (logSize + (off_t)len + 1 > LOG_CAP) trimLog();
    if (logFile < 0) return;
    struct iovec parts[2] = {{(void*)line, len}, {(void*)"\n", 1}};
    if (writev(logFile, parts, 2) != (ssize_t)len + 1) {
        runLogClose(); /* storage full, or gone: logcat only from here */
        return;
    }
    logSize += (off_t)len + 1;
    if (logHeadLines < LOG_HEAD_LINES && logSize <= LOG_HEAD_MAX) {
        logHead = logSize;
        logHeadLines++;
    } else {
        logHeadLines = LOG_HEAD_LINES;
    }
}
