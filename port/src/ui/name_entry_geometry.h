#pragma once

#include <algorithm>
#include <cmath>

namespace menu {

struct NameEntryPoint {
    float x, y;
};

struct NameEntryRect {
    NameEntryPoint min, max;

    bool contains(NameEntryPoint point) const {
        return point.x >= min.x && point.y >= min.y && point.x < max.x && point.y < max.y;
    }
};

struct NameEntryGeometry {
    static constexpr int gridTop = 46;
    static constexpr int cellHeight = 16;
    static constexpr int cellWidth = 8;
    static constexpr int endExtension = 16;

    float unit;
    NameEntryPoint origin;

    NameEntryGeometry(float width, float height)
        : unit(std::max(1.0f, std::floor(std::min(width / 320, height / 240)))),
          origin{std::floor((width - 320 * unit) / 2), std::floor((height - 240 * unit) / 2)} {}

    NameEntryPoint at(float x, float y) const {
        return {origin.x + x * unit, origin.y + y * unit};
    }

    NameEntryPoint cellPosition(int row, int col) const {
        return at(68 + (col / 5) * 48 + (col % 5) * cellWidth, gridTop + row * cellHeight);
    }

    NameEntryRect hitRect(int row, int col, bool end) const {
        const auto p = cellPosition(row, col);
        return {{end ? p.x - endExtension * unit : p.x, p.y},
                {p.x + cellWidth * unit, p.y + cellHeight * unit}};
    }

    // Return the next row-major hit. END can overlap a letter in the preceding cells.
    template <typename IsBlank, typename IsEnd>
    int hitCell(NameEntryPoint point, int rows, int columns, IsBlank blank, IsEnd end, int first = 0) const {
        for (int i = first; i < rows * columns; ++i) {
            const int row = i / columns, col = i % columns;
            if (!blank(row, col) && hitRect(row, col, end(row, col)).contains(point)) return i;
        }
        return -1;
    }
};

} // namespace menu
