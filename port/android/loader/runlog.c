/* The Android runs' log files (runlog.h). */

#define _GNU_SOURCE 1 /* st_mtim */
#include "runlog.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

/* ---- the files ---- */

#define RUNS 3
#define PATH_SIZE 1024
static const char* const runs[RUNS] = {"last-run", "previous-run", "older-run"}; /* the newest first */

/* folder/<run><-part>.log, runs[run]'s, as runLogOpen names the first; 0 when it does not fit. */
static int runPath(char out[PATH_SIZE], const char* folder, int run, const char* part) {
    int n = snprintf(out, PATH_SIZE, "%s/%s%s%s.log", folder, runs[run], part[0] != '\0' ? "-" : "", part);
    return n > 0 && n < PATH_SIZE;
}

/* Whether a file is at path, and when it was last written. */
static int written(const char* path, struct timespec* when) {
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return 0;
    *when = st.st_mtim;
    return 1;
}

static int before(struct timespec a, struct timespec b) {
    return a.tv_sec != b.tv_sec ? a.tv_sec < b.tv_sec : a.tv_nsec < b.tv_nsec;
}

/* The name runs[run] free in logs: its file and the older ones each move to the next name, as far as the first
 * name that is free already; the oldest is dropped when none is. 0 when a file would not move. */
static int makeRoom(const char* logs, int run, const char* part) {
    char from[PATH_SIZE], to[PATH_SIZE];
    struct timespec when;
    int end = run;
    while (end < RUNS - 1 && runPath(to, logs, end, part) && written(to, &when)) end++;
    for (; end > run; end--) {
        if (!runPath(from, logs, end - 1, part) || !runPath(to, logs, end, part) || rename(from, to) != 0) return 0;
    }
    return 1;
}

/* The files an older version left in folder itself: into logs, the newest first, each after the files there that
 * are not older than it (and after the one moved before it). One older than three others is of no use: removed. */
static void moveOldFiles(const char* folder, const char* logs, const char* part) {
    int at = 0;
    for (int i = 0; i < RUNS; i++) {
        char old[PATH_SIZE], path[PATH_SIZE];
        struct timespec when, other;
        if (!runPath(old, folder, i, part) || !written(old, &when)) continue;
        for (int k = at; k < RUNS; k++) {
            if (runPath(path, logs, k, part) && written(path, &other) && !before(other, when)) at = k + 1;
        }
        if (at >= RUNS) {
            remove(old);
        } else if (makeRoom(logs, at, part) && runPath(path, logs, at, part) && rename(old, path) == 0) {
            at++;
        }
    }
}

/* ---- the lines about the app and the device ---- */

#define VALUE_SIZE 96

/* A value as a piece of a line: no control characters, cut to fit (not within a UTF-8 character). */
static const char* piece(char out[VALUE_SIZE], const char* value) {
    if (value == NULL || value[0] == '\0') return "unknown";
    size_t n = 0;
    for (; value[n] != '\0' && n < VALUE_SIZE - 1; n++) {
        unsigned char c = (unsigned char)value[n];
        out[n] = c < 0x20 || c == 0x7f ? '?' : value[n];
    }
    if (value[n] != '\0') {
        while (n > 0 && ((unsigned char)value[n] & 0xc0) == 0x80) n--; /* to the start of the one cut */
    }
    out[n] = '\0';
    return out;
}

static void aboutLines(const RunLogAbout* about) {
    char line[4 * VALUE_SIZE], a[VALUE_SIZE], b[VALUE_SIZE], c[VALUE_SIZE];
    snprintf(line, sizeof line, "App: %s", piece(a, about->app));
    runLogLine(line, strlen(line));
    snprintf(line, sizeof line, "Device: %s %s", piece(a, about->maker), piece(b, about->model));
    runLogLine(line, strlen(line));
    snprintf(line, sizeof line, "Android: %s (SDK %s), build %s", piece(a, about->release), piece(b, about->sdk),
             piece(c, about->build));
    runLogLine(line, strlen(line));
}

/* ---- the run ---- */

void runLogStart(const char* folder, const char* part, const RunLogAbout* about) {
    char logs[PATH_SIZE];
    if (folder == NULL) return;
    int n = snprintf(logs, sizeof logs, "%s/logs", folder);
    if (n <= 0 || n >= (int)sizeof logs) return;
    mkdir(logs, 0770); /* there already, or not to be made: then nothing below finds a place in it */
    moveOldFiles(folder, logs, part);
    makeRoom(logs, 0, part);
    runLogOpen(logs, part);
    aboutLines(about);
}
