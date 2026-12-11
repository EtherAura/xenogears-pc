#include "ui/name_entry_grid.h"

#include <cstdio>
#include <cstdlib>

constexpr int ROWS = 4;
constexpr int COLUMNS = 6;

static const char letters[ROWS][COLUMNS + 1] = {
    "      ",
    " A  B ",
    " C    ",
    "  D   ",
};

static void expectStep(const char* description, int row, int col, int dRow, int dCol,
                       int expectedRow, int expectedCol) {
    const auto blank = [](int r, int c) {
        const bool end = r == ROWS - 1 && c == COLUMNS - 1;
        return letters[r][c] == ' ' && !end;
    };
    menu::stepNameEntryGrid(ROWS, COLUMNS, row, col, dRow, dCol, blank);
    if (row != expectedRow || col != expectedCol) {
        std::fprintf(stderr, "ui_nameentry_grid_test: %s reached (%d, %d), expected (%d, %d)\n",
                     description, row, col, expectedRow, expectedCol);
        std::exit(1);
    }
}

int main() {
    expectStep("right wrap across blanks", 1, 4, 0, 1, 1, 1);
    expectStep("left wrap across blanks", 1, 1, 0, -1, 1, 4);
    expectStep("down wrap across blanks", 2, 1, 1, 0, 1, 1);
    expectStep("up wrap across blanks", 1, 1, -1, 0, 2, 1);
    expectStep("right onto END with an empty letter", 3, 2, 0, 1, 3, 5);
    expectStep("row with only the starting cell eligible", 2, 1, 0, 1, 2, 1);
    expectStep("column with only the starting cell eligible", 1, 4, 1, 0, 1, 4);
    expectStep("fully blank row", 0, 3, 0, 1, 0, 3);
    expectStep("fully blank column", 2, 3, 1, 0, 2, 3);
}
