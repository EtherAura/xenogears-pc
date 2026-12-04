#pragma once

#ifdef PLATFORM_PC
#include <cmath>
#include <cstdint>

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

private:
    LegendFamily family_ = LegendFamily::Unset;
    float motion_ = 0;
    int motionEvents_ = 0;
    std::uint64_t motionAt_ = 0;
};
#endif
