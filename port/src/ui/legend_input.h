#pragma once

#ifdef PLATFORM_PC
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>

// Whether a signed gamepad axis value is deliberate enough to show the
// controller's buttons: a trigger only when its magnitude is strictly above
// the fixed absolute cutoff 8192 (independent of the stick dead zone), a
// stick only when strictly above its dead zone (deadzonePercent of 32767,
// floored at 30 percent), so a resting thumb or a drifting stick leaves a
// keyboard player's legend alone.
inline bool legendAxisDeliberate(int value, bool trigger, int deadzonePercent) {
    int v = std::abs(value);
    int dead = std::max(deadzonePercent, 30) * 32767 / 100;
    return trigger ? v > 8192 : v > dead;
}

enum class LegendInputEvent { KeyboardMouse, Controller, MouseMotion };
enum class LegendFamily { Unset, KeyboardMouse, Controller };

class LegendInput {
public:
    LegendFamily family() const { return family_; }
    void setInitialFamily(LegendFamily family) { family_ = family; }

    void note(LegendInputEvent event, bool mouseEnabled = false, bool touchMouse = false,
              std::uint64_t timestamp = 0, float xrel = 0, float yrel = 0) {
        switch (event) {
        case LegendInputEvent::KeyboardMouse:
            family_ = LegendFamily::KeyboardMouse;
            break;
        case LegendInputEvent::Controller:
            motion_ = 0;
            motionEvents_ = 0;
            family_ = LegendFamily::Controller;
            break;
        case LegendInputEvent::MouseMotion:
            if (touchMouse || !mouseEnabled) break;
            if (timestamp - motionAt_ > 250000000ull) {
                motion_ = 0;
                motionEvents_ = 0;
            }
            motionAt_ = timestamp;
            motion_ += std::fabs(xrel) + std::fabs(yrel);
            if (++motionEvents_ >= 2 && motion_ >= 12) family_ = LegendFamily::KeyboardMouse;
            break;
        }
    }

    // A controller was removed and othersLeft controllers remain connected:
    // with the legend showing a controller's buttons and none left, it falls
    // back to the keyboard; otherwise nothing changes (an Unset legend stays
    // Unset, so the menu's first look still decides).
    void noteControllerRemoved(int othersLeft) {
        if (family_ == LegendFamily::Controller && othersLeft == 0) note(LegendInputEvent::KeyboardMouse);
    }

private:
    LegendFamily family_ = LegendFamily::Unset;
    float motion_ = 0;
    int motionEvents_ = 0;
    std::uint64_t motionAt_ = 0;
};
#endif
