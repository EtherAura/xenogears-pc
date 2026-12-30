#pragma once

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <vector>

#include "backlog_scroll.h"
#include "imgui.h"
#include "system/backlog.h"

namespace menu::backlog_layout {

using backlog_scroll::LINE;
constexpr int GAP = 8;

struct Item {
    BacklogEntry e;
    int top, height; // in the content, game pixels
    int textX;       // the text's left: BACKLOG_FACE_TEXT right of a portrait's face (at 0), else 0
};

// Keep the same entry in view when the other language wraps differently.
struct Anchor {
    uint32_t made = 0;
    int offset = 0;
};

inline Anchor anchor(const std::vector<Item>& items, int scroll) {
    for (const Item& it : items) {
        if (it.top + it.height > scroll) return {it.e.made, scroll - it.top};
    }
    return {};
}

inline int restore(const std::vector<Item>& items, Anchor at, int fallback) {
    for (const Item& it : items) {
        if (it.e.made == at.made) return it.top + std::min(at.offset, it.height - LINE);
    }
    return fallback;
}

inline int captionHeight(ImFont* font, const char* text, int width) {
    if (font == nullptr || text == nullptr) return LINE;
    ImVec2 size = font->CalcTextSizeA((float)LINE, FLT_MAX, (float)width, text);
    return std::max(LINE, (int)ceilf(size.y / LINE) * LINE);
}

// Lay out the entries oldest first and return the content height.
template <typename GetEntry>
int layout(std::vector<Item>& items, ImFont* font, int width, int count, GetEntry get) {
    items.clear();
    int y = 0;
    for (int i = 0; i < count; i++) {
        Item it{};
        if (!get(i, &it.e)) continue;
        it.height = it.e.text != nullptr ? captionHeight(font, it.e.text, width) : it.e.rows * LINE;
        if (it.height <= 0) continue;
        if (it.e.face != nullptr && it.e.text == nullptr) {
            // The face left of the text, as the game's window places them.
            it.textX = BACKLOG_FACE_TEXT;
            it.height = std::max(it.height, BACKLOG_FACE);
        }
        if (!items.empty()) y += GAP;
        it.top = y;
        y += it.height;
        items.push_back(it);
    }
    return y;
}

} // namespace menu::backlog_layout
