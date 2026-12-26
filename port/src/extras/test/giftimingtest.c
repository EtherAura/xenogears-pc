#include "gif_timing.h"

static int checks;
#include "test/check.h"

int main(void) {
    const double rates[] = {50, 59.826, 59.94, 60};
    for (int i = 0; i < 4; i++) {
        double rate = rates[i];
        XgGifTiming timing = xgGifTiming(rate);
        CHECK(timing.ticks == (rate == 50 ? 1 : 2));
        int elapsed = 0;
        for (int ticks = 0; ticks < 600; ticks += timing.ticks) {
            int delay = xgGifDelay(&timing, 1, 0);
            CHECK(delay >= 2);
            elapsed += delay;
            CHECK(fabs(elapsed - (ticks + timing.ticks) * 100.0 / rate) <= 1.0);
        }
        CHECK(fabs(elapsed / 100.0 - 600 / rate) <= 0.01);
        CHECK(xgGifDelay(&timing, 0, 0) == 50);
        CHECK(timing.done && timing.elapsed == elapsed + 50);

        /* Neither a pose with no controller nor a sequence that never
         * ends can run over the cap or need a very short last delay. */
        for (int active = 0; active <= 1; active++) {
            timing = xgGifTiming(rate);
            elapsed = 0;
            while (!timing.done && elapsed < 2000) {
                int delay = xgGifDelay(&timing, active, 0);
                CHECK(delay >= 2);
                elapsed += delay;
            }
            CHECK(timing.done && elapsed == 2000);
        }
        timing = xgGifTiming(rate);
        CHECK(xgGifDelay(&timing, 1, 1) == 50 && timing.done);
        timing = xgGifTiming(rate);
        while (timing.elapsed < 1970) CHECK(xgGifDelay(&timing, 1, 0) >= 2);
        CHECK(xgGifDelay(&timing, 0, 0) >= 2 && timing.done && timing.elapsed == 2000);
    }
    printf("GIF timing: %d checks passed\n", checks);
    return 0;
}
