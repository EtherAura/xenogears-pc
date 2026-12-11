#include "ui/backlog_layout.h"

#undef NDEBUG // Keep these assertions active in Release builds.
#include <cassert>

int main() {
    using namespace menu::backlog_layout;

    ImGui::CreateContext();
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    ImFont* font = atlas->AddFontDefault();
    assert(atlas->Build());

    constexpr char caption[] = "word word word";
    constexpr int wide = 160;
    constexpr int narrow = 44;
    assert(captionHeight(font, caption, wide) == 14);
    assert(captionHeight(font, caption, narrow) == 42);
    assert(captionHeight(nullptr, caption, narrow) == 14);
    assert(captionHeight(font, nullptr, narrow) == 14);

    BacklogEntry entries[6]{};
    entries[1].rows = 2;
    entries[3].text = caption;
    entries[4].rows = 1;
    auto get = [&entries](int index, BacklogEntry* out) {
        *out = entries[index];
        return true;
    };
    std::vector<Item> items;

    assert(layout(items, font, wide, 6, get) == 72);
    assert(items.size() == 3);
    assert(items[0].top == 0 && items[0].height == 28);
    assert(items[1].top == 36 && items[1].height == 14);
    assert(items[2].top == 58 && items[2].height == 14);

    assert(layout(items, font, narrow, 6, get) == 100);
    assert(items.size() == 3);
    assert(items[0].top == 0 && items[0].height == 28);
    assert(items[1].top == 36 && items[1].height == 42);
    assert(items[2].top == 86 && items[2].height == 14);

    assert(layout(items, font, narrow, 0, get) == 0);
    assert(items.empty());
    ImGui::DestroyContext();
}
