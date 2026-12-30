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
    for (int i = 0; i < 6; ++i) entries[i].made = i + 1;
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
    Anchor last = anchor(items, 58);
    Anchor gap = anchor(items, 54);

    assert(layout(items, font, narrow, 6, get) == 100);
    assert(items.size() == 3);
    assert(items[0].top == 0 && items[0].height == 28);
    assert(items[1].top == 36 && items[1].height == 42);
    assert(items[2].top == 86 && items[2].height == 14);
    assert(restore(items, last, -1) == 86 && restore(items, gap, -1) == 82);
    Anchor inside = anchor(items, 64);
    assert(layout(items, font, wide, 6, get) == 72);
    assert(restore(items, inside, -1) == 36); // The caption shrank to one line.

    assert(layout(items, font, narrow, 0, get) == 0);
    assert(items.empty());

    // A text with a portrait: the face at the left, the text 0x44 right of it,
    // as tall as the face at least; one without: as before.
    static const uint32_t face[BACKLOG_FACE * BACKLOG_FACE] = {};
    BacklogEntry withFace[4]{};
    withFace[0].rows = 2;
    withFace[0].portrait = -1;
    withFace[1].rows = 2;
    withFace[1].portrait = 7;
    withFace[1].face = face;
    withFace[2].rows = 6;
    withFace[2].portrait = 7;
    withFace[2].face = face;
    withFace[3].rows = 1;
    withFace[3].portrait = -1;
    auto getFace = [&withFace](int index, BacklogEntry* out) {
        *out = withFace[index];
        return true;
    };
    assert(layout(items, font, wide, 4, getFace) == 28 + GAP + 64 + GAP + 84 + GAP + 14);
    assert(items.size() == 4);
    assert(items[0].textX == 0 && items[0].top == 0 && items[0].height == 28);
    assert(items[1].textX == 0x44 && items[1].textX == BACKLOG_FACE_TEXT && items[1].top == 36 && items[1].height == 64);
    assert(items[2].textX == 0x44 && items[2].top == 108 && items[2].height == 84);
    assert(items[3].textX == 0 && items[3].top == 200 && items[3].height == 14);
    // The entries without a face lay out as they did (the first test's, again).
    assert(layout(items, font, wide, 6, get) == 72);
    for (const Item& it : items) assert(it.textX == 0);
    ImGui::DestroyContext();
}
