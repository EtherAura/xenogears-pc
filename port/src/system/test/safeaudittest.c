/*
 * The safe-point audit (safeaudit.c, xg-4htah): a stretch without a safe point
 * is counted once it passes SAFE_WAIT (120) vblanks, even when the game parks
 * only every 2nd or 3rd vblank and the run steps over 121, and before any safe
 * point the run is measured in vblanks since the first park, not in parks.
 *
 * The vblank count is a counter this test sets (hwVSyncCount); the report is
 * the audit's own, written to a temporary file by its periodic dump, which
 * fires at every DUMP_VBLANKS-th park (1200) and shows the parks before it.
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
#include <unistd.h>

#define DUMP_PARKS 1200 /* safeaudit.c DUMP_VBLANKS */

static char path[256];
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
    unsigned long long stretches, longest;
    unsigned waits, missed;   /* entries, and their missed saves summed */
    unsigned longestMissed;   /* the longest stretch of an entry with a missed save */
} Report;

static int readReport(Report* r) {
    memset(r, 0, sizeof *r);
    FILE* f = fopen(path, "r");
    if (f == NULL) return 0;
    char line[512];
    int head = 0;
    while (fgets(line, sizeof line, f) != NULL) {
        const char* s = strstr(line, "for this build only): ");
        if (strncmp(line, "stretches", 9) == 0 && s != NULL) {
            head = sscanf(s + strlen("for this build only): "), "%llu, longest %llu", &r->stretches, &r->longest) == 2;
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
    return head;
}

static int run(void) {
    const char* dir = getenv("TMPDIR");
    snprintf(path, sizeof path, "%s/safeaudittest-XXXXXX", dir != NULL && dir[0] != '\0' ? dir : "/tmp");
    int fd = mkstemp(path);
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
    CHECK(r.stretches == 0); /* 1200 parks, but only 120 vblanks */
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
    CHECK(r.stretches == 2);
    CHECK(r.longest == 300);
    CHECK(r.missed == 2);
    CHECK(r.longestMissed == 300); /* the wait's entry: one missed save */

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
