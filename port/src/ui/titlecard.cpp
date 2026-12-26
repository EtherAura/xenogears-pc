// Titles are part of the host overlay. All requests and drawing run on
// the game thread, before the finished picture goes to a present worker.
#include "titlecard.h"
#include "gpu/gpu.h"
#include "skin.h"
#include "system/uihooks.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>

namespace {

constexpr uint64_t appear = 500, disappear = 700, waitLimit = 10000;
enum { FILM = 1, WINDOW, CORNER };

struct Card {
    std::string text;
    uint64_t posted, duration;
    uint64_t end = 0;       // zero until its first picture
    uint64_t pausedLeft = 0; // time left when hidden by a menu or movie
    bool noRoom = false;    // at least one layout attempt failed
};
Card current, next;

void advance(uint64_t now) {
    if (current.text.empty() || current.pausedLeft) return;
    if (now < (current.end ? current.end : current.posted + waitLimit)) return;
    if (!current.end && current.noRoom)
        std::fprintf(stderr, "titlecard: no room for '%s'\n", current.text.c_str());
    current = std::move(next);
    next = {};
    if (now >= current.posted + waitLimit) current = {};
    presentTitleCardUntil(current.text.empty() ? 0 : current.posted + waitLimit);
}

struct Rect {
    int x, y, w, h;
};

// Work in whole game pixels, rounding the visible edges inward. Include
// the window's 8-pixel glow, or room for the last glyph's overhang and the
// shadow or rule, when checking for collisions.
bool place(int look, Rect picture, int unit, int width, int size, int rows, int below,
           const TouchControl* controls, int count, Rect& text) {
    int left = picture.x, top = picture.y, bottom = top + picture.h;
    int height = size * rows;
    int limit = (below + unit - 1) / unit;
    int x = look == CORNER ? left + 16 : left + (picture.w - width) / 2;
    int y = top + picture.h * 3 / 4 - height / 2;
    int dx = 2, dy = 0, extra = 3;
    if (look == WINDOW) {
        dx = 12 + 8;
        dy = 7 + 8;
        extra = dy;
        y = std::max(top, limit) + 8 + dy;
    } else if (look == CORNER) {
        y = bottom - 16 - height - extra;
    }
    int right = x + width + (look == WINDOW ? dx : size + 2);
    // Moving past a control can put us over an earlier one. Each pass
    // moves strictly up (the top window down) or settles.
    for (;;) {
        if (y - dy < std::max(top, limit) || y + height + extra > bottom) return false;
        int before = y;
        for (int i = 0; i < count; ++i) {
            const TouchControl& c = controls[i];
            if (x - dx > (c.x + c.w / 2) / unit || right < (c.x - c.w / 2) / unit) continue;
            int a = int(std::floor((c.y - c.h / 2) / unit));
            int b = int(std::ceil((c.y + c.h / 2) / unit));
            if (y + height + extra < a || y - dy > b) continue;
            y = look == WINDOW ? b + 2 + dy : a - 2 - height - extra;
        }
        if (before == y) break;
    }
    text = {x, y, width, height};
    return true;
}

struct Line {
    const char* from;
    const char* to;
    int width;
};

// A film title steps down from double size before wrapping. Choose the
// blank that leaves the two lines closest in width.
int linesFor(ImFont* font, const std::string& text, int unit, int room, int& size, Line lines[2]) {
    auto line = [&](const char* from, const char* to) {
        float w = font->CalcTextSizeA(float(size * unit), FLT_MAX, 0, from, to).x;
        return Line{from, to, int(std::ceil(w / unit))};
    };
    const char* from = text.c_str();
    const char* to = from + text.size();
    lines[0] = line(from, to);
    // Double the side margins too: the native font draws the last glyph's
    // whole cell, even when its advance is only a few pixels.
    if (size > 14 && lines[0].width > room - 32) {
        size = 14;
        lines[0] = line(from, to);
    }
    if (lines[0].width <= room) return 1;
    int best = room + 1;
    for (const char* p = from + 1; p < to - 1; ++p) {
        if (*p != ' ') continue;
        Line a = line(from, p);
        if (a.width > room) break;
        Line b = line(p + 1, to);
        if (b.width <= room && std::abs(a.width - b.width) < best) {
            lines[0] = a;
            lines[1] = b;
            best = std::abs(a.width - b.width);
        }
    }
    return best <= room ? 2 : 0;
}

// As for drawNotice, the inner frame grows by 32 game pixels per 1/60 s.
// The text comes two frames after it opens and goes before it closes.
bool window(ImDrawList* dl, Rect text, int unit, uint64_t elapsed, uint64_t left) {
    int w = text.w + 24, h = text.h + 14;
    int whole = std::max(w, h), steps = (whole + 31) / 32;
    int frame = int(elapsed * 60 / 1000);
    int closing = std::max(0, steps - int(left * 60 / 1000));
    int k = closing ? whole - closing * 32 : std::min(steps, frame + 1) * 32;
    if (k <= 0) return false;
    int dw = std::min(w, k), dh = std::min(h, k);
    int x = text.x - 12 + (w - dw) / 2, y = text.y - 7 + (h - dh) / 2;
    float oldUnit = skin::unit();
    ImGuiStyle oldStyle = ImGui::GetStyle();
    skin::setUnit(float(unit));
    skin::box(dl, ImVec2(x * unit, y * unit), ImVec2((x + dw) * unit, (y + dh) * unit));
    skin::setUnit(oldUnit);
    ImGui::GetStyle() = oldStyle;
    return frame >= steps + 1 && !closing;
}

} // namespace

extern "C" void titleCardShow(const char* text, int milliseconds) {
    if (!text || !*text) return;
    uint64_t now = titlecard::nowMs();
    advance(now);
    Card card{text, now, appear + std::max(0, milliseconds) + disappear};
    for (char& c : card.text) if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    if (current.text.empty()) {
        current = std::move(card);
        presentTitleCardUntil(now + waitLimit);
    } else {
        next = std::move(card);
    }
}

extern "C" void titleCardDrop(void) {
    current = {};
    next = {};
    presentTitleCardUntil(0);
}

extern "C" int titleCardShown(void) {
    if (!current.text.empty()) advance(titlecard::nowMs());
    return !current.text.empty();
}

namespace titlecard {

bool ready(bool menuOpen, bool movie) {
    if (!titleCardShown()) return false;
    if (!menuOpen && !movie && skin::native() && skin::dialogueFont()) return true;
    if (current.end && !current.pausedLeft) {
        uint64_t now = nowMs();
        if (now < current.end) {
            current.pausedLeft = current.end - now;
            // The cache decision precedes uiRecord. Even if the pause runs
            // past the old deadline, the first resumed frame must not be
            // cached with a title on it. draw sets the new deadline.
            presentTitleCardUntil(UINT64_MAX);
        }
    }
    return false;
}

void draw(ImDrawList* dl, int look, const int picture[4], int unit, int below,
          const TouchControl* controls, int count) {
    ImFont* font = skin::dialogueFont();
    int x = (picture[0] + unit - 1) / unit, y = (picture[1] + unit - 1) / unit;
    Rect visible{x, y, (picture[0] + picture[2]) / unit - x, (picture[1] + picture[3]) / unit - y};
    int size = look == FILM ? 28 : 14;
    Line lines[2] = {};
    int n = linesFor(font, current.text, unit, visible.w - (look == WINDOW ? 48 : 32), size, lines);
    Rect text{};
    bool fits = n && place(look, visible, unit, std::max(lines[0].width, lines[1].width),
                           size, n, below, controls, count, text);
    if (!fits) current.noRoom = true;

    uint64_t now = nowMs();
    // Only the first picture needs room to start the clock. A paused title
    // resumes its countdown even if it no longer fits.
    if (current.pausedLeft || (!current.end && fits)) {
        current.end = now + (current.pausedLeft ? current.pausedLeft : current.duration);
        current.pausedLeft = 0;
        presentTitleCardUntil(current.end);
    }
    if (!fits || now >= current.end) return;
    uint64_t left = current.end - now, elapsed = current.duration - left;
    float opacity = std::min({1.0f, float(elapsed) / appear, float(left) / disappear});
    if (opacity == 0) return;

    const ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
    if (pio.DrawCallback_SetSamplerNearest) dl->AddCallback(pio.DrawCallback_SetSamplerNearest, nullptr);
    int first = dl->VtxBuffer.Size;
    if (look != WINDOW || window(dl, text, unit, elapsed, left)) {
        for (int i = 0; i < n; ++i) {
            const Line& line = lines[i];
            int tx = text.x + (look == CORNER ? 0 : (text.w - line.width) / 2);
            int ty = text.y + i * size;
            auto write = [&](int dx, int dy, ImU32 color) {
                ImVec2 at((tx + dx) * unit, (ty + dy) * unit);
                dl->AddText(font, float(size * unit), at, color, line.from, line.to);
            };
            if (look == FILM) {
                write(2, 1, IM_COL32(0, 0, 0, 72));
                write(1, 2, IM_COL32(0, 0, 0, 72));
                write(1, 1, IM_COL32(0, 0, 0, 136));
            }
            write(0, 0, IM_COL32_WHITE);
        }
        if (look == CORNER) {
            int bottom = text.y + text.h + 3;
            dl->AddRectFilled(ImVec2(text.x * unit, (bottom - 1) * unit),
                              ImVec2((text.x + text.w) * unit, bottom * unit), IM_COL32(255, 255, 255, 160));
        }
    }
    // Glyph bearings need not be on the game's grid. Fade just this card,
    // including the skin's textured border and half-transparent background.
    for (int i = first; i < dl->VtxBuffer.Size; ++i) {
        ImDrawVert& v = dl->VtxBuffer[i];
        v.pos.x = std::round(v.pos.x / unit) * unit;
        v.pos.y = std::round(v.pos.y / unit) * unit;
        int alpha = int((v.col >> IM_COL32_A_SHIFT) * opacity + 0.5f);
        v.col = (v.col & ~IM_COL32_A_MASK) | (ImU32(alpha) << IM_COL32_A_SHIFT);
    }
    if (pio.DrawCallback_SetSamplerLinear) dl->AddCallback(pio.DrawCallback_SetSamplerLinear, nullptr);
}

} // namespace titlecard
