/* The vblank's lock to the display (system/displaylock.c, included whole) without a window, a GPU
 * or a clock (xg-bjl8n): when display_lock locks and lets go, the clock rate it asks for, the
 * tolerance's clamp, and when a changed period, display or setting is seen. The game's vblank
 * period and hwSetClockRate are stubs; XG_DISPLAY_HZ gives the display's refresh. presentWindow
 * and gvkPresentModeChanged stay undefined (weak), as in a build without the GPU layer. */
#define _GNU_SOURCE 1
#include "../displaylock.c"

static int checks;
#include "test/check.h"

static double period;         /* the game's vblank period */
static double clockRate = 1;  /* the last rate asked for; the clock starts at 1 */
static int rateCalls;

double hwVSyncPeriod(void) { return period; }
void hwSetClockRate(double rate) {
    clockRate = rate;
    rateCalls++;
}

/* The C library's environment, which displaylock.c reads; NULL unsets. */
static void setEnv(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value != NULL ? value : ""); /* an empty value removes it */
#else
    if (value != NULL) setenv(name, value, 1);
    else unsetenv(name);
#endif
}

static void vblanks(int n) {
    while (n-- > 0) displayLockVBlank();
}

/* Locked or not, the clock's rate, and how often a rate was asked for since the start. */
static int state(int locked, double rate, int calls) {
    return displayLockFifo() == locked && fabs(clockRate - rate) < 1e-12 && rateCalls == calls;
}

int main(void) {
    setEnv("XG_SETTINGS", "none"); /* before the first settings call: no file is read */
    setEnv("XG_DISPLAY_LOCK", NULL);
    setEnv("XG_DISPLAY_LOCK_TOLERANCE", NULL);

    /* display_lock unset: off, the clock left alone. The first vblank looks, then every 30th. */
    setEnv("XG_DISPLAY_HZ", "60");
    period = 1 / 59.94;
    CHECK(state(0, 1, 0));
    vblanks(1);
    CHECK(state(0, 1, 0));
    vblanks(60);
    CHECK(state(0, 1, 0));

    /* Turned on: seen at the 30th vblank. 0.03 Hz apart is within the default tolerance, 0.05. */
    settingsPin("display_lock", "1");
    setEnv("XG_DISPLAY_HZ", "59.97");
    vblanks(29);
    CHECK(state(0, 1, 0));
    vblanks(1);
    CHECK(state(1, 59.97 / 59.94, 1));

    /* Another display, 0.06 Hz apart: outside it, and seen at the 30th vblank too. */
    setEnv("XG_DISPLAY_HZ", "60");
    vblanks(29);
    CHECK(state(1, 59.97 / 59.94, 1));
    vblanks(1);
    CHECK(state(0, 1, 2));

    /* A changed period is seen at the next vblank, whichever way it goes. */
    period = 1 / 59.98;
    vblanks(1);
    CHECK(state(1, 60 / 59.98, 3));
    period = 1 / 59.826;
    vblanks(1);
    CHECK(state(0, 1, 4));
    vblanks(30);
    CHECK(state(0, 1, 4));

    /* A wider tolerance locks the same pair, 0.174 Hz apart. */
    settingsPin("display_lock_tolerance", "0.24");
    vblanks(29);
    CHECK(state(0, 1, 4));
    vblanks(1);
    CHECK(state(1, 60 / 59.826, 5));

    /* 0.326 Hz apart does not lock, whatever tolerance is asked for. */
    settingsPin("display_lock_tolerance", "5");
    setEnv("XG_DISPLAY_HZ", "59.5");
    vblanks(29);
    CHECK(state(1, 60 / 59.826, 5));
    vblanks(1);
    CHECK(state(0, 1, 6));

    /* The clamp to 0.24 Hz by itself: near 60 Hz the 0.4% bound on the rate refuses what it
     * refuses, at 100 Hz that bound is 0.4 Hz. 0.3 Hz apart does not lock, 0.2 does. */
    period = 1.0 / 100;
    setEnv("XG_DISPLAY_HZ", "100.3");
    vblanks(1);
    CHECK(state(0, 1, 6));
    setEnv("XG_DISPLAY_HZ", "100.2");
    vblanks(29);
    CHECK(state(0, 1, 6));
    vblanks(1);
    CHECK(state(1, 1.002, 7));

    /* No refresh known (no XG_DISPLAY_HZ, no window): no lock. */
    setEnv("XG_DISPLAY_HZ", NULL);
    vblanks(29);
    CHECK(state(1, 1.002, 7));
    vblanks(1);
    CHECK(state(0, 1, 8));

    /* 60 Hz for 59.94 with the wider tolerance; then turned off: let go at the 30th vblank. */
    setEnv("XG_DISPLAY_HZ", "60");
    period = 1 / 59.94;
    vblanks(1);
    CHECK(state(1, 60 / 59.94, 9));
    settingsPin("display_lock", "0");
    vblanks(29);
    CHECK(state(1, 60 / 59.94, 9));
    vblanks(1);
    CHECK(state(0, 1, 10));

    printf("display lock: %d checks passed\n", checks);
    return 0;
}
