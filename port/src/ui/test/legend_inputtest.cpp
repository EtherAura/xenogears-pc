#include "ui/legend_input.h"

#include <cstdio>
#include <cstdlib>

static void expect(const LegendInput& input, LegendFamily family, const char* step) {
    if (input.family() != family) {
        std::fprintf(stderr, "ui_legend_inputtest: unexpected shortcut family after %s\n", step);
        std::exit(1);
    }
}

int main() {
    constexpr bool f1MouseEnabled = true;
    constexpr bool touchMouse = false;
    constexpr std::uint64_t start = 1000000000;
    constexpr std::uint64_t afterPause = start + 250000001;

    LegendInput jump;
    jump.note(LegendInputEvent::Controller); // Gamepad button down.
    expect(jump, LegendFamily::Controller, "gamepad button before pointer jump");
    jump.note(LegendInputEvent::MouseMotion, f1MouseEnabled, touchMouse, start, 12, 0);
    expect(jump, LegendFamily::Controller, "one 12-coordinate pointer jump");

    LegendInput motion;
    motion.note(LegendInputEvent::Controller); // Gamepad button down.
    expect(motion, LegendFamily::Controller, "gamepad button before spaced motion");
    motion.note(LegendInputEvent::MouseMotion, f1MouseEnabled, touchMouse, start, 6, 0);
    expect(motion, LegendFamily::Controller, "first 6-coordinate sample");
    motion.note(LegendInputEvent::MouseMotion, f1MouseEnabled, touchMouse, afterPause, 6, 0);
    expect(motion, LegendFamily::Controller, "second sample after 250000001 ns");
    motion.note(LegendInputEvent::MouseMotion, f1MouseEnabled, touchMouse, afterPause + 1, 6, 0);
    expect(motion, LegendFamily::KeyboardMouse, "third sample immediately after the second");

    LegendInput mixedMotion;
    mixedMotion.note(LegendInputEvent::Controller, f1MouseEnabled);
    expect(mixedMotion, LegendFamily::Controller, "gamepad button before touch motion");
    mixedMotion.note(LegendInputEvent::MouseMotion, f1MouseEnabled, true, start, 6, 0);
    mixedMotion.note(LegendInputEvent::MouseMotion, f1MouseEnabled, true, start + 1, 6, 0);
    expect(mixedMotion, LegendFamily::Controller, "two touch-origin samples");
    mixedMotion.note(LegendInputEvent::MouseMotion, f1MouseEnabled, touchMouse, start + 2, 6, 0);
    expect(mixedMotion, LegendFamily::Controller, "first real sample after touch motion");
    mixedMotion.note(LegendInputEvent::MouseMotion, f1MouseEnabled, touchMouse, start + 3, 6, 0);
    expect(mixedMotion, LegendFamily::KeyboardMouse, "second real sample after touch motion");
}
