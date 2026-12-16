/*
 * The stall watchdog (stall.c) and the app's lifecycle (xg-mrj.3.19): no
 * report while the app is in the background, however long, nor a recovery
 * line on the return, and a stall in the foreground still reported. SDL's
 * lifecycle events go through SDL_PushEvent to stall.c's own event watch; the
 * watch thread's polls are stallPoll calls, the game's safe points a counter.
 * No thread, no sleep, no window.
 */

#include <SDL3/SDL.h>
#include <stdio.h>

#include "system/system.h"

static int checks;
#define CHECK_DETAIL SDL_GetError()
#include "test/check.h"

static uint32_t heartbeat;

uint32_t hwHeartbeat(void) {
    return heartbeat;
}

uint32_t hwVSyncCount(void) {
    return 100; /* running */
}

int quitRequested(void) {
    return 0;
}

static int app(SDL_EventType type) {
    SDL_Event e;
    SDL_zero(e);
    e.type = type;
    return SDL_PushEvent(&e);
}

/* n polls without a safe point; how many reported, how many recovered. */
static void polls(int n, int* reports, int* recoveries) {
    for (int i = 0; i < n; i++) {
        int r = stallPoll();
        *reports += r == STALL_REPORTED;
        *recoveries += r == STALL_RECOVERED;
    }
}

static int run(void) {
    int reports = 0, recoveries = 0;

    CHECK(SDL_Init(SDL_INIT_EVENTS));
    int limit = stallSetup("2000");
    CHECK(limit > 1);

    /* Running: a safe point each poll is no stall. */
    for (int i = 0; i < 3 * limit; i++) {
        heartbeat++;
        polls(1, &reports, &recoveries);
    }
    CHECK(reports == 0 && recoveries == 0);

    /* A stall in the foreground: one report at the limit, then recovered. */
    polls(limit - 1, &reports, &recoveries);
    CHECK(reports == 0);
    polls(1, &reports, &recoveries);
    CHECK(reports == 1);
    polls(limit, &reports, &recoveries);
    CHECK(reports == 1);
    heartbeat++;
    polls(1, &reports, &recoveries);
    CHECK(recoveries == 1);

    /* Home: SDL sends both "to the background" events and blocks the game
     * thread, for three limits. */
    reports = recoveries = 0;
    heartbeat++;
    polls(1, &reports, &recoveries);
    polls(limit / 2, &reports, &recoveries); /* stuck a while already as it goes */
    CHECK(app(SDL_EVENT_WILL_ENTER_BACKGROUND));
    CHECK(app(SDL_EVENT_DID_ENTER_BACKGROUND));
    polls(3 * limit, &reports, &recoveries);
    CHECK(reports == 0);

    /* Back: the game has not reached its first safe point yet for most of a
     * limit; then it does, and that is no recovery. */
    CHECK(app(SDL_EVENT_WILL_ENTER_FOREGROUND));
    CHECK(app(SDL_EVENT_DID_ENTER_FOREGROUND));
    polls(limit - 1, &reports, &recoveries);
    CHECK(reports == 0);
    heartbeat++;
    polls(1, &reports, &recoveries);
    CHECK(reports == 0 && recoveries == 0);

    /* Away and back between two polls. */
    polls(limit / 2, &reports, &recoveries);
    CHECK(app(SDL_EVENT_WILL_ENTER_BACKGROUND));
    CHECK(app(SDL_EVENT_DID_ENTER_FOREGROUND));
    polls(limit - 1, &reports, &recoveries);
    CHECK(reports == 0);
    heartbeat++;
    polls(1, &reports, &recoveries);
    CHECK(reports == 0 && recoveries == 0);

    /* A fresh stall after the return is still one: reported at the limit. */
    CHECK(app(SDL_EVENT_WILL_ENTER_BACKGROUND));
    polls(limit, &reports, &recoveries);
    CHECK(app(SDL_EVENT_DID_ENTER_FOREGROUND));
    polls(1, &reports, &recoveries); /* the poll that sees the return */
    polls(limit - 1, &reports, &recoveries);
    CHECK(reports == 0);
    polls(1, &reports, &recoveries);
    CHECK(reports == 1);
    heartbeat++;
    polls(1, &reports, &recoveries);
    CHECK(recoveries == 1);

    /* From here the platform tells the pause and the return itself
     * (stallAway, Android's activity pause and resume: xg-083gy), and SDL's
     * events can come late: the game thread delivers them from its pump, and
     * it may be blocked before it gets there. */

    /* (a) Away and back between two polls, told directly: no report, and the
     * first safe point after it is no recovery. */
    reports = recoveries = 0;
    heartbeat++;
    polls(1, &reports, &recoveries);
    polls(limit / 2, &reports, &recoveries);
    stallAway(1);
    stallAway(0);
    polls(limit - 1, &reports, &recoveries);
    CHECK(reports == 0);
    heartbeat++;
    polls(1, &reports, &recoveries);
    CHECK(reports == 0 && recoveries == 0);

    /* (b) A stall already reported before the pause was known: the pause and
     * the return, then the game moves on, is no recovery for the time away. */
    polls(limit, &reports, &recoveries);
    CHECK(reports == 1);
    stallAway(1);
    polls(3 * limit, &reports, &recoveries);
    CHECK(reports == 1);
    stallAway(0);
    polls(limit / 2, &reports, &recoveries);
    heartbeat++;
    polls(1, &reports, &recoveries);
    CHECK(reports == 1 && recoveries == 0);
    /* The same with the pause and the return both told between two polls. */
    polls(limit, &reports, &recoveries);
    CHECK(reports == 2);
    stallAway(1);
    stallAway(0);
    heartbeat++;
    polls(1, &reports, &recoveries);
    CHECK(reports == 2 && recoveries == 0);
    /* And the count starts again from the return: a stall after it is
     * reported a full limit after the return, and recovered. */
    polls(limit, &reports, &recoveries);
    CHECK(reports == 3);
    stallAway(1);
    polls(limit, &reports, &recoveries);
    stallAway(0);
    polls(1, &reports, &recoveries); /* the poll that sees the return */
    polls(limit - 1, &reports, &recoveries);
    CHECK(reports == 3);
    polls(1, &reports, &recoveries);
    CHECK(reports == 4 && recoveries == 0);
    heartbeat++;
    polls(1, &reports, &recoveries);
    CHECK(recoveries == 1);

    /* (c) Delayed delivery: the direct notices come at the pause and the
     * return, with the game thread blocked across both; SDL's events come
     * only after the return, once the game thread pumps. */
    reports = recoveries = 0;
    heartbeat++;
    polls(1, &reports, &recoveries);
    polls(limit / 2, &reports, &recoveries); /* blocked before the pump */
    stallAway(1);
    polls(3 * limit, &reports, &recoveries);
    CHECK(reports == 0);
    stallAway(0);
    polls(limit - 1, &reports, &recoveries);
    CHECK(reports == 0);
    heartbeat++;
    polls(1, &reports, &recoveries);
    CHECK(reports == 0 && recoveries == 0);
    CHECK(app(SDL_EVENT_WILL_ENTER_BACKGROUND));
    CHECK(app(SDL_EVENT_DID_ENTER_BACKGROUND));
    heartbeat++;
    polls(1, &reports, &recoveries);
    CHECK(app(SDL_EVENT_WILL_ENTER_FOREGROUND));
    CHECK(app(SDL_EVENT_DID_ENTER_FOREGROUND));
    heartbeat++;
    polls(1, &reports, &recoveries);
    CHECK(reports == 0 && recoveries == 0);
    /* A late "to the background" hides no stall in the foreground, and a late
     * "back" takes no recovery away from one. */
    CHECK(app(SDL_EVENT_WILL_ENTER_BACKGROUND));
    polls(limit, &reports, &recoveries);
    CHECK(reports == 1);
    CHECK(app(SDL_EVENT_DID_ENTER_FOREGROUND));
    heartbeat++;
    polls(1, &reports, &recoveries);
    CHECK(reports == 1 && recoveries == 1);

    /* (d) A stall in the foreground with no pause: reported at the limit,
     * once, then recovered, as before. */
    reports = recoveries = 0;
    heartbeat++;
    polls(1, &reports, &recoveries);
    polls(limit - 1, &reports, &recoveries);
    CHECK(reports == 0);
    polls(1, &reports, &recoveries);
    CHECK(reports == 1);
    polls(limit, &reports, &recoveries);
    CHECK(reports == 1 && recoveries == 0);
    heartbeat++;
    polls(1, &reports, &recoveries);
    CHECK(reports == 1 && recoveries == 1);

    /* The off values: no limit, so no watch. These leave the poll interval
     * alone (they are not under 300 ms and above 0). */
    CHECK(stallSetup("0") == 0);
    CHECK(stallSetup("-1") == 0);
    CHECK(stallSetup("abc") == 0);

    /* A short limit (the hitch finder): 100 ms polls every 33 ms, so the
     * report comes on the 3rd poll without a safe point (the sub-second
     * message), the recovery on the next safe point (the short line). A second
     * setup adds stall.c's event watch again; no lifecycle event follows. */
    CHECK(stallSetup("100") == 3);
    CHECK(stallPoll() == STALL_QUIET);
    CHECK(stallPoll() == STALL_QUIET);
    CHECK(stallPoll() == STALL_REPORTED);
    CHECK(stallPoll() == STALL_QUIET); /* once per stall */
    heartbeat++;
    CHECK(stallPoll() == STALL_RECOVERED);
    heartbeat++;
    CHECK(stallPoll() == STALL_QUIET);

    /* Under 10 ms: the interval would be 10 ms, longer than the limit, so off.
     * Last, since it leaves the interval at 10 ms. */
    CHECK(stallSetup("5") == 0);

    SDL_Quit();
    return 0;
}

int main(void) {
    int status = run();
    printf("stallwatchtest: %d checks, %s\n", checks, status == 0 ? "ok" : "FAILED");
    return status;
}
