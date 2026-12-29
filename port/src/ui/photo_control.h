// The photo camera between two pictures. Buttons are presses, the stick and
// key axes are rates, and pointer travel and wheel ticks are already deltas.
#pragma once

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
extern "C" {
#include "system/pad.h"
#include "system/photo.h"
}

namespace photo {

struct Input {
    PadPhotoCamera axes{};
    double dragX = 0, dragY = 0; // right and down, in screen heights
    double wheel = 0;
    int step = 0; // L1 +1, R1 -1
    bool reset = false, end = false;
};

inline bool changed(const PhotoView& before) {
    const PhotoView& now = *photoView();
    return before.turn != now.turn || before.tilt != now.tilt || before.distance != now.distance ||
           before.right != now.right || before.up != now.up;
}

inline PhotoStep control(const Input& in, double elapsed, bool world, bool& refused) {
    refused = false;
    if (in.end) return PHOTO_END;
    const PhotoView before = *photoView();
    if (in.reset) {
        photoSetView(nullptr);
    } else {
        PhotoView view = before;
        // The game's L1 subtracts an eighth of a turn from the rotation
        // about Y. That adds an eighth to the eye's atan2(z, x).
        if (in.step && photoStepAllowed(in.step)) view.turn += 45 * in.step;
        else if (in.step) refused = true;
        if (photoFree()) {
            constexpr double degrees = 180 / 3.14159265358979323846;
            double dt = std::clamp(elapsed, 0.0, 0.05);
            // The world map's stick turns the game's Y rotation directly.
            view.turn += (world ? -1 : 1) * degrees * TURN_SPEED * (in.axes.turn * dt + in.dragX);
            view.tilt += degrees * TILT_SPEED * (in.axes.tilt * dt - in.dragY);
            view.distance *= std::exp(ZOOM_SPEED * (in.axes.zoom * dt - std::clamp(in.wheel, -64.0, 64.0) / 8));
            view.right += in.axes.right * dt * 0.5;
            view.up += in.axes.up * dt * 0.5;
        }
        photoSetView(&view);
    }
    // Read back the actual wish. Pushing against a limit costs no redraw.
    return changed(before) ? PHOTO_REDRAW : PHOTO_SAME;
}

void begin(int kind, Uint64 now);
PhotoStep frame(PadPhotoCamera axes, Uint64 now);
} // namespace photo
