/* Which runs ask for the player's priority (system/cores.h coresAsksPriority):
 * a watched run on the real clock, started at nice 0, where the system's
 * limit lets a user's process reach it; no other. */
#include "system/cores.h"

static int checks;
#include "test/check.h"

int main(void) {
    /* RLIMIT_NICE's value for a floor of nice n is 20 - n: 25 lets a process reach -5. */
    long enough = 20 - CORES_PLAYER_NICE;
    CHECK(CORES_PLAYER_NICE < 0 && CORES_PLAYER_NICE >= -20);
    CHECK(coresAsksPriority(0, 0, 0, 0, enough));
    CHECK(coresAsksPriority(0, 0, 0, 0, 40));         /* (root, or a limit of -20) */
    CHECK(!coresAsksPriority(0, 0, 0, 0, enough - 1)); /* the system would refuse */
    CHECK(!coresAsksPriority(0, 0, 0, 0, 0));          /* most systems as installed */
    CHECK(!coresAsksPriority(1, 0, 0, 0, 40));         /* process_priority=off */
    CHECK(!coresAsksPriority(0, 1, 0, 0, 40));         /* headless */
    CHECK(!coresAsksPriority(0, 0, 1, 0, 40));         /* the stepped clock */
    for (int nice = -20; nice <= 19; nice++) {         /* started at another nice: its starter chose */
        CHECK(coresAsksPriority(0, 0, 0, nice, 40) == (nice == 0));
    }
#if defined(__linux__) && !defined(__ANDROID__)
    CoreHint hint = {0};
    const uint64_t tick = 1000000000 / 60;
    /* One long tick, even a very long one, cannot arm the hint alone. */
    CHECK(!coreHintTick(&hint, 10 * tick));
    for (int i = 0; i < 30; ++i) CHECK(!coreHintTick(&hint, tick - 1));
    CHECK(!coreHintTick(&hint, tick));
    for (int i = 0; i < 29; ++i) CHECK(!coreHintTick(&hint, 0));
    CHECK(coreHintTick(&hint, tick));
    /* Faster work can sustain the request. Light work must let it go. */
    for (int i = 0; i < 60; ++i) CHECK(coreHintTick(&hint, tick * 3 / 4));
    for (int i = 0; i < 29; ++i) CHECK(coreHintTick(&hint, tick * 3 / 4 - 1));
    CHECK(!coreHintTick(&hint, 0));
    CHECK(!coreHintTick(&hint, tick));
    CHECK(coreHintTick(&hint, tick));
#endif
    printf("corestest: %d checks passed\n", checks);
    return 0;
}
