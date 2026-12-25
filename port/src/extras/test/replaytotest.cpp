/* The sprite viewer's way back to an animation's step (replay_to.h), on a
 * counter for the animation: the step it was at, held to what a bookmark
 * replays, and nothing run when the animation does not start. */
#include "replay_to.h"

#include <cstdio>

static int checks, failures;
#include "test/check.h"

/* The counter as the test's restart leaves it when the animation does not
 * start: no step drawn. */
static const int notStarted = 0;

static const struct {
    int steps;
    bool starts;
    int result, calls; /* calls: of step */
} cases[] = {
    {57, true, 57, 56},
    {2, true, 2, 1},
    /* Held to 10000 after the first. */
    {10001, true, 10001, 10000},
    {20000, true, 10001, 10000},
    /* The first step, which the restart draws. */
    {1, true, 1, 0},
    {0, true, 1, 0},
    /* An animation that does not start. */
    {57, false, 0, 0},
};

int main() {
    for (int i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++) {
        const auto& c = cases[i];
        int counter = -7, restarts = 0, calls = 0;
        int result = extras::replayTo(
            c.steps,
            [&] {
                restarts++;
                counter = c.starts ? 1 : notStarted;
                return c.starts;
            },
            [&] {
                calls++;
                counter++;
            });
        const int counted = c.starts ? c.result : notStarted;
        EXPECTF(result == c.result && counter == counted && calls == c.calls && restarts == 1,
                "case %d, %d steps, %s: expected %d, counter %d, %d calls of step, 1 restart; came %d, counter %d, "
                "%d calls, %d restarts",
                i, c.steps, c.starts ? "starts" : "does not start", c.result, counted, c.calls, result, counter, calls,
                restarts);
    }
    if (failures) {
        fprintf(stderr, "replay to: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("replay to: %d checks passed\n", checks);
    return 0;
}
