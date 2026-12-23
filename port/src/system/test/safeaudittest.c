/*
 * The safe-point audit (safeaudit.c, xg-4htah): a stretch without a safe point
 * is counted once it passes SAFE_WAIT (120) vblanks, even when the game parks
 * only every 2nd or 3rd vblank and the run steps over 121, and before any safe
 * point the run is measured in vblanks since the first park, not in parks.
 *
 * The vblank count is a counter this test sets (hwVSyncCount); the report is
 * the audit's own, written to a temporary file by its periodic dump, which
 * fires at every DUMP_VBLANKS-th park (1200). The total, coverage counts,
 * percentage and stretches all describe the parks before the triggering one.
 * In a child, a file-size limit forces one dump to fail. The previous report
 * must survive intact until the next dump replaces it after the limit lifts.
 * Separate children check that a 1023-byte path gets a periodic report and
 * that one more byte leaves the prefix file alone through normal exit.
 * No thread, no sleep, no clock. Elsewhere than Linux (glibc) the audit does
 * nothing, and this checks only that its two calls are harmless.
 */

#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks;
#include "test/check.h"

void safeAuditSafePoint(void);
void safeAuditVBlank(void);

static uint32_t vblank;

uint32_t hwVSyncCount(void) {
    return vblank;
}

void stallNameOf(void* p, char* out, size_t size) {
    snprintf(out, size, "%p", p);
}

#if defined(__linux__) && defined(__GLIBC__)
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#define DUMP_PARKS 1200 /* safeaudit.c DUMP_VBLANKS */
#define MAX_PATH_BYTES 1023 /* safeaudit.c au.path, excluding the terminator */

static char path[MAX_PATH_BYTES + 1];
static int parks;

static void removeReport(void) {
    remove(path); /* registered before the audit's own atexit dump, so it runs after it */
}

static void park(void) {
    parks++;
    safeAuditVBlank();
}

/* Parks at the current vblank until the next park is the one that dumps. */
static void padToDump(void) {
    while ((parks + 1) % DUMP_PARKS != 0) park();
}

typedef struct {
    unsigned long long total, covered, uncovered;
    double percent;
    unsigned long long stretches, longest;
    unsigned waits, missed;   /* entries, and their SAFE_WAIT crossings summed */
    unsigned longestMissed;   /* the longest stretch of an entry with a crossing */
    char stretchLine[512];
    int buildOnly;
} Report;

static int readReport(Report* r) {
    memset(r, 0, sizeof *r);
    FILE* f = fopen(path, "r");
    if (f == NULL) return 0;
    char line[sizeof r->stretchLine];
    int coverage = 0, stretches = 0;
    for (int row = 1; fgets(line, sizeof line, f) != NULL; row++) {
        if (strstr(line, "this build only") != NULL) r->buildOnly = 1;
        if (row == 1) {
            coverage = sscanf(line, "safe-point audit (XG_SAFE_AUDIT): vblanks %llu, near a safe point %llu "
                                    "(%lf%%), without %llu", &r->total, &r->covered, &r->percent, &r->uncovered) == 4;
            if (coverage) fputs(line, stdout);
            continue;
        }
        if (row == 2) {
            char end;
            strcpy(r->stretchLine, line);
            stretches = sscanf(line, "stretches longer than 120 vblanks without a safe point "
                                     "(slot save notice threshold): %llu, longest %llu vblanks%c",
                               &r->stretches, &r->longest, &end) == 3 && end == '\n';
            continue;
        }
        int n;
        unsigned seen, longest, missed;
        if (sscanf(line, "wait %d: seen %u vblanks, longest stretch %u, missed saves %u", &n, &seen, &longest,
                   &missed) == 4) {
            r->waits++;
            r->missed += missed;
            if (missed > 0 && longest > r->longestMissed) r->longestMissed = longest;
        }
    }
    fclose(f);
    return coverage && stretches;
}

static int reportTemplate(char* name, size_t size) {
    const char* dir = getenv("TMPDIR");
    int n = snprintf(name, size, "%s/safeaudittest-XXXXXX", dir != NULL && dir[0] != '\0' ? dir : "/tmp");
    return n >= 0 && (size_t)n < size;
}

static int newReport(void) {
    return reportTemplate(path, sizeof path) ? mkstemp(path) : -1;
}

static const char seed[] = "previous complete report\n";

static int checkSeed(void) {
    FILE* f = fopen(path, "rb");
    CHECK(f != NULL);
    char bytes[sizeof seed]; /* room for one byte past the seed */
    size_t n = fread(bytes, 1, sizeof bytes, f);
    int complete = feof(f) && !ferror(f);
    CHECK(fclose(f) == 0);
    CHECK(n == sizeof seed - 1);
    CHECK(complete);
    CHECK(memcmp(bytes, seed, sizeof seed - 1) == 0);
    return 0;
}

static int limitedDump(int fd, const char* tmp) {
    CHECK(write(fd, seed, sizeof seed - 1) == sizeof seed - 1);
    CHECK(close(fd) == 0);
    CHECK(setenv("XG_SAFE_AUDIT", path, 1) == 0);
    padToDump(); /* initialise the audit and count uncovered parks before limiting output */

    struct rlimit saved;
    CHECK(getrlimit(RLIMIT_FSIZE, &saved) == 0);
    struct rlimit limit = saved;
    limit.rlim_cur = 32;
    CHECK(signal(SIGXFSZ, SIG_IGN) != SIG_ERR);
    CHECK(setrlimit(RLIMIT_FSIZE, &limit) == 0);
    park();
    /* Even a CHECK diagnostic could go to a regular file under the limit. */
    if (setrlimit(RLIMIT_FSIZE, &saved) != 0) return 1;

    CHECK(checkSeed() == 0);
    CHECK(access(tmp, F_OK) == -1 && errno == ENOENT);

    padToDump();
    park();
    Report r;
    CHECK(readReport(&r));
    CHECK(r.waits > 0);
    CHECK(access(tmp, F_OK) == -1 && errno == ENOENT);
    FILE* f = fopen(path, "r");
    CHECK(f != NULL);
    char line[512];
    while (fgets(line, sizeof line, f) != NULL) CHECK(strstr(line, seed) == NULL);
    CHECK(feof(f) && !ferror(f));
    CHECK(fclose(f) == 0);
    return 0;
}

static int waitForChild(pid_t child) {
    int status;
    pid_t waited = -1;
    if (child > 0) {
        do {
            waited = waitpid(child, &status, 0);
        } while (waited < 0 && errno == EINTR);
    }
    CHECK(child > 0 && waited == child);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    return 0;
}

/* Fork before the parent's first audit call. The parent owns cleanup even if
 * the child dies by signal, and _exit skips all exit handlers and stdio flushes. */
static int checkFailedDump(void) {
    CHECK(fflush(NULL) == 0);
    int fd = newReport();
    CHECK(fd >= 0);
    char tmp[sizeof path + 4];
    snprintf(tmp, sizeof tmp, "%s.new", path);
    pid_t child = fork();
    if (child == 0) _exit(limitedDump(fd, tmp));
    close(fd);
    int result = waitForChild(child);
    remove(path);
    remove(tmp);
    return result;
}

static int pathDump(const char* dest, int overlong) {
    CHECK(setenv("XG_SAFE_AUDIT", dest, 1) == 0);
    padToDump();
    park();
    CHECK(parks == DUMP_PARKS);
    if (overlong) {
        park(); /* go past the periodic dump, then exercise the exit handler too */
    } else {
        Report r;
        CHECK(readReport(&r));
        CHECK(r.waits > 0);
        char tmp[sizeof path + 4];
        snprintf(tmp, sizeof tmp, "%s.new", path);
        CHECK(access(tmp, F_OK) == -1 && errno == ENOENT);
    }
    return 0;
}

static int paddedPaths(const char* dir) {
    int n = snprintf(path, sizeof path, "%s/report", dir);
    CHECK(n > 0 && (size_t)n < sizeof path);
    /* Keep the same leaf as the short path. A doubled slash fills an odd gap. */
    char dest[MAX_PATH_BYTES + 2];
    size_t gap = MAX_PATH_BYTES - (size_t)n;
    size_t i = strlen(dir) + 1;
    memcpy(dest, path, i);
    if (gap % 2) dest[i++] = '/';
    for (size_t j = 0; j < gap / 2; j++) {
        dest[i++] = '.';
        dest[i++] = '/';
    }
    strcpy(dest + i, "report");

    for (int extra = 0; extra <= 1; extra++) {
        if (extra) {
            FILE* f = fopen(path, "wb");
            CHECK(f != NULL);
            size_t written = fwrite(seed, 1, sizeof seed - 1, f);
            CHECK(fclose(f) == 0);
            CHECK(written == sizeof seed - 1);
            strcat(dest, "x");
        }
        CHECK(strlen(dest) == MAX_PATH_BYTES + (size_t)extra);
        CHECK(fflush(NULL) == 0);
        pid_t child = fork();
        if (child == 0) exit(pathDump(dest, extra));
        CHECK(waitForChild(child) == 0);
    }
    return checkSeed(); /* after any exit dump */
}

static int checkPathLengths(void) {
    char dir[sizeof path];
    CHECK(reportTemplate(dir, sizeof dir));
    CHECK(mkdtemp(dir) != NULL);
    DIR* d = opendir(dir);
    if (d == NULL) rmdir(dir);
    CHECK(d != NULL);
    int result = paddedPaths(dir);
    /* Clean up even on failure. Neither .new nor the longer name may exist. */
    rewinddir(d);
    int extra = 0;
    struct dirent* e;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        if (strcmp(e->d_name, "report") != 0) extra++;
        unlinkat(dirfd(d), e->d_name, 0);
    }
    closedir(d);
    CHECK(rmdir(dir) == 0);
    CHECK(extra == 0);
    return result;
}

static int run(void) {
    /* Each child inherits an unread audit and no removeReport exit handler. */
    CHECK(checkFailedDump() == 0);
    CHECK(checkPathLengths() == 0);
    int fd = newReport();
    CHECK(fd >= 0);
    close(fd);
    atexit(removeReport);
    CHECK(setenv("XG_SAFE_AUDIT", path, 1) == 0);
    Report r;

    /* Before any safe point, a park every 3 vblanks from the first park at
     * vblank 1000 (padded with parks at that vblank, which add nothing to the
     * run, so the dump falls where it shows the parks up to vblank 1120). */
    vblank = 1000;
    park();
    while (parks < DUMP_PARKS - 41) park();
    for (int k = 1; k <= 40; k++) {
        vblank = 1000 + 3 * (uint32_t)k;
        park();
    }
    CHECK(parks == DUMP_PARKS - 1);
    vblank = 1123;
    park(); /* dumps the parks up to vblank 1120, then counts this one */
    CHECK(readReport(&r));
    printf("no safe point yet, up to 120 vblanks after the first park: stretches %llu, longest %llu\n", r.stretches,
           r.longest);
    CHECK(r.total == 1199);
    CHECK(r.covered == 0);
    CHECK(r.percent == 0.0);
    CHECK(r.uncovered == 1199);
    CHECK(r.stretches == 0); /* 1199 parks, but only 120 vblanks */
    CHECK(r.longest == 120);
    CHECK(r.missed == 0);
    padToDump();
    park();
    CHECK(readReport(&r));
    printf("no safe point yet, 123 vblanks after the first park: stretches %llu, longest %llu, missed %u\n",
           r.stretches, r.longest, r.missed);
    CHECK(r.stretches == 1);
    CHECK(r.longest == 123);
    CHECK(r.missed == 1);
    CHECK(strcmp(r.stretchLine, "stretches longer than 120 vblanks without a safe point "
                                "(slot save notice threshold): 1, longest 123 vblanks\n") == 0);
    CHECK(!r.buildOnly);

    /* A safe point at vblank 10000, then a park every 2 vblanks up to 10300:
     * the run goes 120, 122, never 121. */
    vblank = 10000;
    safeAuditSafePoint();
    for (vblank = 10002; vblank <= 10300; vblank += 2) park();
    /* A fresh safe point and covered parks up to the dump. */
    vblank = 10302;
    safeAuditSafePoint();
    padToDump();
    park();
    CHECK(readReport(&r));
    printf("a park every 2 vblanks for 300 after a safe point: stretches %llu, longest %llu, missed %u (longest "
           "with a miss %u)\n", r.stretches, r.longest, r.missed, r.longestMissed);
    CHECK(r.covered > 0 && r.uncovered > 0);
    CHECK(r.total == r.covered + r.uncovered);
    CHECK(r.total == (unsigned long long)(parks - 1));
    char expected[16];
    snprintf(expected, sizeof expected, "%.1f", 100.0 * (double)r.covered / (double)r.total);
    CHECK(r.percent == strtod(expected, NULL));
    CHECK(r.stretches == 2);
    CHECK(r.longest == 300);
    CHECK(r.missed == 2);
    CHECK(r.longestMissed == 300); /* the wait's entry crossed SAFE_WAIT once */

    /* Covered parks reset the run: a second stretch after them counts again. */
    for (vblank = 10304; vblank <= 10500; vblank += 3) park();
    vblank = 10502;
    safeAuditSafePoint();
    padToDump();
    park();
    CHECK(readReport(&r));
    printf("a second stretch after covered parks: stretches %llu, missed %u\n", r.stretches, r.missed);
    CHECK(r.stretches == 3);
    CHECK(r.missed == 3);
    return 0;
}

#else

static int run(void) {
    for (int i = 0; i < 300; i++) {
        vblank++;
        if (i % 50 == 0) safeAuditSafePoint();
        safeAuditVBlank();
    }
    checks++;
    return 0;
}

#endif

int main(void) {
    int status = run();
    printf("safeaudittest: %d checks, %s\n", checks, status ? "FAILED" : "ok");
    return status;
}
