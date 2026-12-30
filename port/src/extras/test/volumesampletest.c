/* The paused menu's volume samples on a made-up millisecond clock. */
#include "volume_sample.h"

static int checks, failures;
#include "test/check.h"

static void choices(void) {
    EXPECT(XG_SAMPLE_COUNT == 4);
    for (int i = 0; i < XG_SAMPLE_COUNT; i++) {
        EXPECT(xgSamples[i].kind == i);
        EXPECT(xgSamples[i].lengthMs > 0);
    }
    const float gains[3][3] = {{0, 0, 0}, {0, 0.0625f, 0.25f}, {0, 0.25f, 1}};
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            EXPECT(xgSampleGain(i * 50, j * 50) == gains[i][j]);
        }
    }
    EXPECT(xgSampleGain(-1, 100) == 0);
    EXPECT(xgSampleGain(100, 110) == 1);
}

static void continuous(int kind) {
    XgSampleState s = {0};
    EXPECT(xgSampleStep(&s, 0, XG_SAMPLE_TICK) == XG_SAMPLE_STOP);
    EXPECT(xgSampleStep(&s, 100, kind) == XG_SAMPLE_START);
    EXPECT(s.playing == &xgSamples[kind] && s.fade == 1);
    EXPECT(xgSampleStep(&s, 2100, XG_SAMPLE_TICK) == XG_SAMPLE_CONTINUE && s.fade == 1);
    EXPECT(xgSampleStep(&s, 2225, XG_SAMPLE_TICK) == XG_SAMPLE_CONTINUE && s.fade == 0.5f);
    EXPECT(xgSampleStep(&s, 2350, XG_SAMPLE_TICK) == XG_SAMPLE_STOP && !s.playing);

    /* Keep moving past the length of the excerpt. Pause, then move again
     * during the fade. The original playback should still be running. */
    EXPECT(xgSampleStep(&s, 3000, kind) == XG_SAMPLE_START);
    for (int t = 3250; t <= 10000; t += 250) {
        EXPECT(xgSampleStep(&s, t, kind) == XG_SAMPLE_CONTINUE && s.fade == 1);
    }
    EXPECT(xgSampleStep(&s, 12125, XG_SAMPLE_TICK) == XG_SAMPLE_CONTINUE && s.fade < 1);
    EXPECT(xgSampleStep(&s, 12200, kind) == XG_SAMPLE_CONTINUE && s.fade == 1);
    EXPECT(s.started == 3000);
    EXPECT(xgSampleStep(&s, 14200, XG_SAMPLE_TICK) == XG_SAMPLE_CONTINUE && s.fade == 1);
    EXPECT(xgSampleStep(&s, 14450, XG_SAMPLE_TICK) == XG_SAMPLE_STOP);
    EXPECT(xgSampleStep(&s, 14500, kind) == XG_SAMPLE_START);
    EXPECT(xgSampleStep(&s, 14501, XG_SAMPLE_END) == XG_SAMPLE_STOP && !s.playing);
}

static void shortSound(int kind) {
    XgSampleState s = {0};
    EXPECT(xgSampleStep(&s, 0, kind) == XG_SAMPLE_START);
    EXPECT(xgSampleStep(&s, 50, kind) == XG_SAMPLE_CONTINUE);
    EXPECT(xgSampleStep(&s, 699, kind) == XG_SAMPLE_CONTINUE);
    EXPECT(xgSampleStep(&s, 700, XG_SAMPLE_TICK) == XG_SAMPLE_START);
    EXPECT(xgSampleStep(&s, 1400, XG_SAMPLE_TICK) == XG_SAMPLE_CONTINUE); /* no further move */
    EXPECT(xgSampleStep(&s, 1401, kind) == XG_SAMPLE_START);
    EXPECT(xgSampleStep(&s, 2100, kind) == XG_SAMPLE_CONTINUE);
    EXPECT(xgSampleStep(&s, 2101, kind) == XG_SAMPLE_START);
    EXPECT(xgSampleStep(&s, 2101 + xgSamples[kind].lengthMs, XG_SAMPLE_TICK) == XG_SAMPLE_STOP);
}

static void changeKind(void) {
    XgSampleState s = {0};
    EXPECT(xgSampleStep(&s, 0, XG_SAMPLE_MUSIC) == XG_SAMPLE_START);
    EXPECT(xgSampleStep(&s, 100, XG_SAMPLE_EFFECT) == XG_SAMPLE_START);
    EXPECT(xgSampleStep(&s, 200, XG_SAMPLE_EFFECT) == XG_SAMPLE_CONTINUE);
    EXPECT(xgSampleStep(&s, 300, XG_SAMPLE_VOICE) == XG_SAMPLE_START);
    EXPECT(s.playing == &xgSamples[XG_SAMPLE_VOICE] && !s.pending);
    EXPECT(xgSampleStep(&s, 1000, XG_SAMPLE_TICK) == XG_SAMPLE_CONTINUE);
    EXPECT(xgSampleStep(&s, 1050, XG_SAMPLE_MOVIE) == XG_SAMPLE_START);
    EXPECT(s.playing == &xgSamples[XG_SAMPLE_MOVIE] && s.fade == 1);
}

int main(void) {
    choices();
    continuous(XG_SAMPLE_MUSIC);
    continuous(XG_SAMPLE_MOVIE);
    shortSound(XG_SAMPLE_EFFECT);
    shortSound(XG_SAMPLE_VOICE);
    changeKind();
    printf("volume samples: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
