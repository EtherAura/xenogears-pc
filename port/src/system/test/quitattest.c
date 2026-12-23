/* XG_QUIT_AT (system/quit_at.c, included whole) without a clock, a game or a thread: which
 * values name a vblank to end at, and what quitAtInit starts for one (xg-zqj6i: a value above
 * 4294967295 wrapped to an early vblank). The clock, quit, save-state and thread calls are
 * stubs; the event and the fallback never run. */
#define _GNU_SOURCE 1
#include <SDL3/SDL.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include "../cores.h"

static int schedules, threads;
static SDL_Thread* testThread(SDL_ThreadFunction fn, const char* name, void* data) {
    (void)fn, (void)name, (void)data;
    threads++;
    return NULL; /* as when none could be made: nothing to detach */
}
#undef hostThreadCreate /* cores.h's inline function or macro, by platform */
#define hostThreadCreate testThread
#include "../quit_at.c"

static int checks, failures;
#include "test/check.h"

static double scheduledAt;
static HwEvent scheduledFn;

uint32_t hwVSyncCount(void) { return 0; }
double hwVBlankToTime(double vblank) { return vblank; }
double hwVSyncPeriod(void) { return 0.5; }
void hwEventHandler(HwEvent fn) { (void)fn; }
void hwScheduleAt(double at, HwEvent fn, void* arg) {
    (void)arg;
    schedules++;
    scheduledAt = at;
    scheduledFn = fn;
}
void quitNow(void) { abort(); }
void quitRequest(void) { abort(); }
int quitRequested(void) { return 0; }
int xgStateLoading(const XgState* s) { (void)s; return 0; }
void xgStateIo(XgState* s, const char* tag, void* p, size_t n) { (void)s, (void)tag, (void)p, (void)n; }

/* The C library's environment, which quit_at.c reads; NULL unsets. */
static void setQuitAt(const char* value) {
#ifdef _WIN32
    _putenv_s("XG_QUIT_AT", value != NULL ? value : ""); /* an empty value removes it */
#else
    if (value != NULL) setenv("XG_QUIT_AT", value, 1);
    else unsetenv("XG_QUIT_AT");
#endif
}

/* A value's text as quitAtInit reads it: envInt is envIntOf of the variable's text. */
static uint32_t parse(const char* value) { return quitAtParse(envIntOf(value, 0)); }

/* quitAtInit again, from a fresh state, with XG_QUIT_AT set to value (NULL: unset). */
static void init(const char* value) {
    quitAt = 0;
    queuedAt = scheduledAt = 0;
    scheduledFn = NULL;
    schedules = threads = 0;
    setQuitAt(value);
    quitAtInit();
    setQuitAt(NULL);
}

static int nothingStarted(void) { return schedules == 0 && threads == 0 && quitAt == 0; }

int main(void) {
    EXPECT(parse("1") == 1);
    EXPECT(parse("600") == 600);
    EXPECT(parse(NULL) == 0);
    EXPECT(parse("") == 0);
    EXPECT(parse("x") == 0);
    EXPECT(parse("0") == 0);
    EXPECT(parse("-5") == 0);
#if LONG_MAX > UINT32_MAX
    EXPECT(parse("4294967295") == UINT32_MAX);
    EXPECT(parse("4294967296") == 0); /* the cast's 0 too: init below tells them apart */
    EXPECT(parse("4294967297") == 0);
#else /* strtol stops at LONG_MAX: a vblank like any other */
    EXPECT(parse("4294967295") == (uint32_t)LONG_MAX);
    EXPECT(parse("4294967297") == (uint32_t)LONG_MAX);
#endif

    init(NULL);
    EXPECT(nothingStarted());
    init("-5");
    EXPECT(nothingStarted());
#if LONG_MAX > UINT32_MAX
    init("4294967296");
    EXPECT(nothingStarted());
    init("4294967297");
    EXPECT(nothingStarted());
#endif

    init("600");
    EXPECT(schedules == 1 && threads == 1 && quitAt == 600);
    EXPECT(scheduledFn == endEvent && scheduledAt == hwVSyncPeriod() && queuedAt == scheduledAt);

    printf("quitattest: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
