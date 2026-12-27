/* The Attack viewer's Play button and its way back to a frame (battle_seek.h),
 * on a record of the calls: a preview with no tick left starts over, and a
 * scene without a move loads again. */
#include "battle_seek.h"

#include <cstdio>
#include <string>

static int checks, failures;
#include "test/check.h"

static const int most = 9000;

static const struct {
    bool playing;
    int frame;
    bool failed;
    int press;
} presses[] = {
    /* No tick left: the last frame, or a preview that failed. */
    {false, 9000, false, XG_PLAY_RESTART},
    {false, 412, true, XG_PLAY_RESTART},
    {false, 0, true, XG_PLAY_RESTART},
    {false, 0, false, XG_PLAY_GO},
    {false, 412, false, XG_PLAY_GO},
    {false, 8999, false, XG_PLAY_GO},
    {true, 412, false, XG_PLAY_PAUSE},
    {true, 9000, false, XG_PLAY_PAUSE},
};

static const struct {
    int selected, frame;
    bool works; /* play or build, whichever is called */
    const char* calls;
} seeks[] = {
    /* A scene without a move. */
    {-1, 0, true, "build, step 0"},
    {-1, 300, true, "build, step 300"},
    {-1, 300, false, "build"},
    {0, 0, true, "play 0, step 0"},
    {5, 120, true, "play 5, step 120"},
    {5, 120, false, "play 5"},
};

static const char* pressName(int press) {
    return press == XG_PLAY_PAUSE ? "PAUSE" : press == XG_PLAY_GO ? "GO" : press == XG_PLAY_RESTART ? "RESTART" : "?";
}

int main() {
    for (int i = 0; i < (int)(sizeof(presses) / sizeof(presses[0])); i++) {
        const auto& p = presses[i];
        const int press = extras::battlePress(p.playing, p.frame, most, p.failed);
        EXPECTF(press == p.press, "press %d, %s at frame %d%s: expected %s, came %s", i,
                p.playing ? "playing" : "paused", p.frame, p.failed ? ", failed" : "", pressName(p.press),
                pressName(press));
    }

    for (int i = 0; i < (int)(sizeof(seeks) / sizeof(seeks[0])); i++) {
        const auto& s = seeks[i];
        std::string calls;
        auto called = [&](const std::string& call) { calls += (calls.empty() ? "" : ", ") + call; };
        const bool worked = extras::battleSeek(
            s.selected, s.frame,
            [&](int selected) {
                called("play " + std::to_string(selected));
                return s.works;
            },
            [&] {
                called("build");
                return s.works;
            },
            [&](int frame) { called("step " + std::to_string(frame)); });
        EXPECTF(worked == s.works && calls == s.calls, "seek %d, move %d to frame %d: expected %s (%s), came %s (%s)", i,
                s.selected, s.frame, s.works ? "true" : "false", s.calls, worked ? "true" : "false", calls.c_str());
    }
    if (failures) {
        fprintf(stderr, "battle seek: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("battle seek: %d checks passed\n", checks);
    return 0;
}
