/* The soft reset (system/reset.c) without a game: which reset main gets, and
 * the order of the reset's hooks.
 *
 * Offline, portSoftReset clears only main's BSS (its data keeps what the game
 * wrote, as on the PS1). Online (netplayActive() returns 1) it restores main's
 * data and BSS, so a previous fight cannot seed the next. The hooks then run
 * in a fixed order: regionalMovieEnd, main's reset, etcSoftReset,
 * portStartPrepare, pcArenaSoftReset (which may swap back to disc 1 after the
 * start's swap), transitionSpeedReset.
 *
 * reset.c is linked alone; every function it calls is a stub here that
 * records the call. */
#include <stdio.h>
#include <string.h>
#include "system/system.h"

static int checks;
static int failures;
#include "test/check.h"

static char record[512]; /* "movie bss:main etc ..." in call order */
static int online;       /* what netplayActive returns */

static void note(const char* what) {
    if (record[0] != '\0') strncat(record, " ", sizeof record - strlen(record) - 1);
    strncat(record, what, sizeof record - strlen(record) - 1);
}

static void noteName(const char* prefix, const char* name) {
    char s[128];
    snprintf(s, sizeof s, "%s:%s", prefix, name);
    note(s);
}

/* What reset.c calls in the rest of the port */
void regionalMovieEnd(void) { note("movie"); }
void portClearModuleBss(const char* name) { noteName("bss", name); }
void portResetModule(const char* name) { noteName("reset", name); }
void etcSoftReset(void) { note("etc"); }
void portStartPrepare(void) { note("start"); }

/* reset.c's weak hooks, made strong */
int netplayActive(void) { return online; }
void pcArenaSoftReset(void) { note("arena"); }
void transitionSpeedReset(void) { note("transition"); }

static void runReset(int netplay) {
    record[0] = '\0';
    online = netplay;
    portSoftReset();
}

int main(void) {
    int orderFailures = 0;

    /* Offline: main's BSS cleared, its data left alone */
    runReset(0);
    EXPECTF(strstr(record, "bss:main") != NULL, "offline record \"%s\"", record);
    EXPECTF(strstr(record, "reset:") == NULL, "offline record \"%s\"", record);
    printf("resettest: offline reset: %s\n", record);

    /* Online: main's data and BSS restored, no separate BSS clear */
    runReset(1);
    EXPECTF(strstr(record, "reset:main") != NULL, "online record \"%s\"", record);
    EXPECTF(strstr(record, "bss:") == NULL, "online record \"%s\"", record);
    printf("resettest: online reset: %s\n", record);

    /* The hooks' order, both ways */
    runReset(0);
    if (strcmp(record, "movie bss:main etc start arena transition") != 0) {
        fprintf(stderr, "resettest: offline order \"%s\"\n", record);
        orderFailures++;
    }
    runReset(1);
    if (strcmp(record, "movie reset:main etc start arena transition") != 0) {
        fprintf(stderr, "resettest: online order \"%s\"\n", record);
        orderFailures++;
    }
    checks += 2;
    printf("resettest: order check: %s\n", orderFailures == 0 ? "ok" : "FAILED");

    if (failures != 0 || orderFailures != 0) {
        fprintf(stderr, "resettest: %d of %d checks failed\n", failures + orderFailures, checks);
        return 1;
    }
    printf("resettest: %d checks passed\n", checks);
    return 0;
}
