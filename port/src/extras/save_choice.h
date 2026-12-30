#ifndef PORT_EXTRAS_SAVE_CHOICE_H
#define PORT_EXTRAS_SAVE_CHOICE_H

#include <string>
#include <vector>
#include "save_vars.h"

namespace extras {
// Take a fresh snapshot on entry or explicit refresh. Keep no pointer into a
// card, and never let a removed save leave its marks behind on the page.
struct SaveChoice {
    struct Source {
        bool live;
        CardGameSave save;
        std::string label;
        uint16_t vars[512];
    };
    std::vector<Source> sources;
    int selected = 0;

    const Source* current() const { return sources.empty() ? nullptr : &sources[selected]; }
    void read(bool fromGame, bool cards = true);
};
} // namespace extras
#endif
