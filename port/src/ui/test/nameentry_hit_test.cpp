#include "ui/name_entry_geometry.h"

#include <cstdio>
#include <cstdlib>

static void checkLayout(int width, int height, int unit, int originX, int originY) {
    constexpr int columns = 20;
    const menu::NameEntryGeometry geometry(width, height);
    const auto end = [](int row, int col) { return row == 1 && col == 19; };
    const auto blank = [&](int row, int col) {
        if (row == 0) return col != 0 && col != 4 && col != 5;
        return col != 18 && !end(row, col);
    };
    // Convert fixture coordinates independently of the production geometry.
    const auto expect = [&](const char* description, float x, float y, int expected, int first = 0) {
        const menu::NameEntryPoint point{originX + x * unit, originY + y * unit};
        const int hit = geometry.hitCell(point, 2, columns, blank, end, first);
        if (hit != expected) {
            std::fprintf(stderr, "ui_nameentry_hit_test: %dx%d, %s hit %d, expected %d\n",
                         width, height, description, hit, expected);
            std::exit(1);
        }
    };

    expect("top edge", 72, 46, 0);
    expect("left edge", 68, 54, 0);
    expect("just above top", 72, 45.5f, -1);
    expect("just left of left edge", 67.5f, 54, -1);
    expect("just inside bottom right", 75.5f, 61.5f, 0);
    expect("bottom edge", 72, 62, -1);
    expect("right edge", 76, 54, -1);
    expect("blank cell interior", 80, 54, -1);
    expect("last cell of first block", 107.5f, 54, 4);
    expect("start of block gap", 108, 54, -1);
    expect("end of block gap", 115.5f, 54, -1);
    expect("first cell of second block", 116, 54, 5);

    expect("just left of END extension", 227.5f, 70, -1);
    expect("left edge of END extension", 228, 70, columns + 19);
    expect("END cell", 244, 70, columns + 19);
    expect("right edge of END", 252, 70, -1);
    expect("overlap hits the letter first", 236, 70, columns + 18);
    expect("overlap also hits END", 236, 70, columns + 19, columns + 19);
}

int main() {
    checkLayout(320, 240, 1, 0, 0);
    checkLayout(701, 531, 2, 30, 25);
}
