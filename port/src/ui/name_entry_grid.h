#pragma once

namespace menu {

template <typename IsBlank>
void stepNameEntryGrid(int rows, int columns, int& row, int& col,
                       int dRow, int dCol, IsBlank blank) {
    for (int i = 0; i < rows * columns; i++) {
        if (dCol != 0) {
            col += dCol;
            if (col < 0) col = columns - 1;
            if (col >= columns) col = 0;
        } else {
            row += dRow;
            if (row < 0) row = rows - 1;
            if (row >= rows) row = 0;
        }
        if (!blank(row, col)) return;
    }
}

} // namespace menu
