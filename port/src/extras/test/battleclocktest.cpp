#include "battle_clock.h"
#include <cmath>

static int checks;
#include "test/check.h"

using namespace extras;

int main() {
    // Each uneven group lasts a tenth of a second.
    const double frames[] = {0.009, 0.037, 0.021, 0.033};
    const double rates[] = {50.0, 59.94};
    const double scales[] = {0.25, 0.5, 1.0};
    for (double rate : rates) {
        for (int speed = 0; speed < 3; speed++) {
            BattleClock clock;
            int ticks = 0;
            for (int i = 0; i < 100; i++)
                for (double seconds : frames)
                    ticks += battleClockSteps(clock, seconds, rate, speed);
            double expected = 10 * rate * scales[speed];
            CHECK(std::abs(ticks - expected) <= 1);
            CHECK(clock.due >= 0 && clock.due < 1);
            CHECK(std::abs(ticks + clock.due - expected) < 1e-9);

            BattleClock background;
            int capped = battleClockSteps(background, 5.0, rate, speed);
            CHECK(std::abs(capped + background.due - 0.1 * rate * scales[speed]) < 1e-9);
        }
    }

    BattleClock clock;
    CHECK(battleClockSteps(clock, 0.04, 50, 0) == 0);
    CHECK(battleClockSteps(clock, 0.02, 50, 1) == 1); // the two half ticks combine
    CHECK(battleClockSteps(clock, 0.02, 50, 2) == 1);

    const int hold = 25;
    for (int i = 0; i < hold; i++)
        CHECK(!battleRepeatNow(true, true, false, i, hold));
    CHECK(battleRepeatNow(true, true, false, hold, hold));
    CHECK(battleRepeatNow(true, true, false, hold + 1, hold));
    CHECK(!battleRepeatNow(true, true, true, hold, hold));
    CHECK(!battleRepeatNow(true, false, false, hold, hold));
    CHECK(!battleRepeatNow(false, true, false, hold, hold));
    printf("Battle clock: %d checks passed\n", checks);
    return 0;
}
