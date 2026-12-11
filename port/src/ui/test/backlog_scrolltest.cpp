#include "ui/backlog_scroll.h"

#undef NDEBUG // Keep these assertions active in Release builds.
#include <cassert>

int main() {
    using namespace menu::backlog_scroll;
    constexpr int content = 420;
    constexpr int height = 140;

    const State first = advance(opened({}), content, height, {});
    assert(first.offset == 280 && first.follow);

    Input input;
    input.pages = -1;
    const State pageUp = advance(first, content, height, input);
    assert(pageUp.offset == 154 && !pageUp.follow);
    input.pages = 1;
    const State pageDown = advance({140, false}, content, height, input);
    assert(pageDown.offset == 266 && !pageDown.follow);
    const State reopen = advance(opened(pageUp), content, height, {});
    assert(reopen.offset == 280 && reopen.follow);

    input = {};
    input.lines = -1;
    const State lineUp = advance(pageUp, content, height, input);
    assert(lineUp.offset == 140 && !lineUp.follow);
    input.lines = 1;
    const State lineDown = advance(lineUp, content, height, input);
    assert(lineDown.offset == 154 && !lineDown.follow);

    input = {};
    input.wheel = 1;
    const State wheelUp = advance(pageUp, content, height, input);
    assert(wheelUp.offset == 112 && !wheelUp.follow);
    input.wheel = -1;
    const State wheelDown = advance(wheelUp, content, height, input);
    assert(wheelDown.offset == 154 && !wheelDown.follow);

    input = {};
    input.pages = -1;
    const State top = advance(wheelUp, content, height, input);
    assert(top.offset == 0 && !top.follow);
    input.pages = 1;
    const State bottom = advance({200, false}, content, height, input);
    assert(bottom.offset == 280 && bottom.follow);

    input = {};
    input.home = true;
    const State home = advance(first, content, height, input);
    assert(home.offset == 0 && !home.follow);
    input = {};
    input.end = true;
    const State end = advance(home, content, height, input);
    assert(end.offset == 280 && end.follow);

    const State empty = advance(pageUp, 0, height, {});
    assert(empty.offset == 0 && !empty.follow);
}
