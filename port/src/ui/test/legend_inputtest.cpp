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

    LegendInput boundaryMotion;
    boundaryMotion.note(LegendInputEvent::Controller);
    expect(boundaryMotion, LegendFamily::Controller, "gamepad button before timeout boundary samples");
    boundaryMotion.note(LegendInputEvent::MouseMotion, f1MouseEnabled, touchMouse, start, 6, 0);
    expect(boundaryMotion, LegendFamily::Controller, "first 6-coordinate sample at the timeout boundary setup");
    boundaryMotion.note(LegendInputEvent::MouseMotion, f1MouseEnabled, touchMouse, start + 250000000, 6, 0);
    expect(boundaryMotion, LegendFamily::KeyboardMouse, "second sample after exactly 250000000 ns");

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

    LegendInput discrete;
    expect(discrete, LegendFamily::Unset, "no input yet");
    discrete.note(LegendInputEvent::KeyboardMouse); // Key or mouse button down.
    expect(discrete, LegendFamily::KeyboardMouse, "first keyboard/mouse press");
    discrete.note(LegendInputEvent::Controller); // Gamepad button down.
    expect(discrete, LegendFamily::Controller, "gamepad button after keyboard/mouse press");
    discrete.note(LegendInputEvent::KeyboardMouse);
    expect(discrete, LegendFamily::KeyboardMouse, "keyboard/mouse press after gamepad button");

    LegendInput nudges;
    nudges.note(LegendInputEvent::Controller);
    expect(nudges, LegendFamily::Controller, "gamepad button before first nudge");
    nudges.note(LegendInputEvent::MouseMotion, f1MouseEnabled, touchMouse, start, 6, 0);
    expect(nudges, LegendFamily::Controller, "first 6-coordinate nudge");
    nudges.note(LegendInputEvent::Controller); // Must clear the motion accumulator.
    expect(nudges, LegendFamily::Controller, "gamepad button between nudges");
    nudges.note(LegendInputEvent::MouseMotion, f1MouseEnabled, touchMouse, start + 1, 6, 0);
    expect(nudges, LegendFamily::Controller, "second nudge after gamepad button reset the motion");

    LegendInput mouseOff;
    mouseOff.note(LegendInputEvent::Controller);
    expect(mouseOff, LegendFamily::Controller, "gamepad button before motion with F1 mouse off");
    mouseOff.note(LegendInputEvent::MouseMotion, false, touchMouse, start, 12, 0);
    mouseOff.note(LegendInputEvent::MouseMotion, false, touchMouse, start + 1, 12, 0);
    expect(mouseOff, LegendFamily::Controller, "two 12-coordinate samples with F1 mouse off");

    // Gamepad axis motion, as menu.cpp noteInput feeds it: each case starts
    // from a keyboard player, so an earlier switch cannot hide a later one.
    struct AxisCase {
        int value;
        bool trigger;
        int deadzonePercent;
        LegendFamily family;
        const char* step;
    };
    static const AxisCase axisCases[] = {
        {9830, false, 10, LegendFamily::KeyboardMouse, "stick 9830 at dead zone 10 (30 percent floor)"},
        {9831, false, 10, LegendFamily::Controller, "stick 9831 at dead zone 10 (30 percent floor)"},
        {16383, false, 50, LegendFamily::KeyboardMouse, "stick 16383 at dead zone 50"},
        {16384, false, 50, LegendFamily::Controller, "stick 16384 at dead zone 50"},
        {-32768, false, 95, LegendFamily::Controller, "stick -32768 at dead zone 95"},
        {8192, true, 90, LegendFamily::KeyboardMouse, "trigger 8192 at stick dead zone 90"},
        {8193, true, 90, LegendFamily::Controller, "trigger 8193 at stick dead zone 90"},
    };
    for (const AxisCase& c : axisCases) {
        LegendInput axis;
        axis.note(LegendInputEvent::KeyboardMouse);
        expect(axis, LegendFamily::KeyboardMouse, "keyboard press before axis motion");
        if (legendAxisDeliberate(c.value, c.trigger, c.deadzonePercent))
            axis.note(LegendInputEvent::Controller);
        expect(axis, c.family, c.step);
    }

    // A controller removed, as menu.cpp noteInput reports it with the count
    // of controllers still connected.
    LegendInput removal;
    removal.note(LegendInputEvent::Controller);
    expect(removal, LegendFamily::Controller, "gamepad button before removals");
    removal.noteControllerRemoved(1);
    expect(removal, LegendFamily::Controller, "removal with another controller left");
    removal.noteControllerRemoved(0);
    expect(removal, LegendFamily::KeyboardMouse, "removal of the last controller");
    removal.note(LegendInputEvent::Controller);
    expect(removal, LegendFamily::Controller, "gamepad button after the last removal");

    LegendInput keyboardRemoval;
    keyboardRemoval.note(LegendInputEvent::KeyboardMouse);
    expect(keyboardRemoval, LegendFamily::KeyboardMouse, "keyboard press before removal");
    keyboardRemoval.noteControllerRemoved(0);
    expect(keyboardRemoval, LegendFamily::KeyboardMouse, "last controller removed from a keyboard player");

    LegendInput unsetRemoval;
    unsetRemoval.noteControllerRemoved(0);
    expect(unsetRemoval, LegendFamily::Unset, "last controller removed before any input");
}
