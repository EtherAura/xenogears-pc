#pragma once

#include <algorithm>
#include <cmath>

namespace menu::backlog_scroll {

constexpr int LINE = 14; // The printer's 13 pixel lines and one pixel between them.

struct State {
    int offset = 0; // Game pixels from the top of the content.
    bool follow = true;
};

struct Input {
    int lines = 0;
    int pages = 0;
    float wheel = 0;
    bool home = false;
    bool end = false;
};

inline State opened(State state) {
    state.follow = true;
    return state;
}

inline State advance(State state, int content, int height, Input input) {
    const int most = std::max(0, content - height);
    const int step = input.lines * LINE + input.pages * (height - LINE) -
                     static_cast<int>(std::lround(input.wheel * 3)) * LINE;
    if (input.home) {
        state.offset = 0;
        state.follow = false;
    }
    if (input.end) state.follow = true;
    if (step != 0) {
        state.offset = std::clamp((state.follow ? most : state.offset) + step, 0, most);
        state.follow = state.offset >= most;
    }
    if (state.follow) state.offset = most;
    state.offset = std::clamp(state.offset, 0, most);
    return state;
}

} // namespace menu::backlog_scroll
