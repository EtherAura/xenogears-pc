#include "sprites_enemy.h"
#include <stdio.h>
#include <string.h>

static int checks, failures;
#include "test/check.h"
static void put32(uint8_t* p, unsigned n) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(n >> (8 * i));
}
static void sheet(uint8_t* p, int columns) {
    put32(p, (unsigned)columns);
    for (int i = 0; i < columns; i++) {
        int at = 4 + 4 * columns + 6 * i;
        put32(p + 4 + 4 * i, (unsigned)at);
        p[at] = p[at + 2] = 1; p[at + 4] = (uint8_t)(0x11 + i);
    }
}
int main(void) {
    /* A model before the first upload, two sprites sharing its sheet with
     * different palettes, and a second upload that ends past the last VRAM
     * column (no sprite follows it here: w below reads the wrap). */
    uint8_t data[216] = {4, 3};
    put32(data + 4, 160);
    int controls[] = {56, 72, 104, 128}, sheets[] = {200, 160, 0, 176};
    for (int i = 0; i < 4; i++) {
        put32(data + 8 + 12 * i, (unsigned)controls[i]);
        put32(data + 12 + 12 * i, (unsigned)sheets[i]);
    }
    data[16] = 1; data[43] = 2;
    sheet(data + 160, 1); sheet(data + 176, 2);
    XgEnemySprite a, b;
    EXPECT(xgEnemySpriteCount(data, sizeof(data)) == 4);
    EXPECT(xgEnemySpriteGet(data, sizeof(data), 0, &a) == -1);
    EXPECT(xgEnemySpriteGet(data, sizeof(data), 1, &a) == 1);
    EXPECT(a.bundleOffset == 72 && a.bundleSize == 88);
    EXPECT(a.sheetOffset == 160 && a.sheetSize == 16 && a.vramX == 576);
    EXPECT(xgEnemySpriteGet(data, sizeof(data), 2, &b) == 1);
    EXPECT(b.sheetOffset == a.sheetOffset && b.vramX == a.vramX && b.palette == 2);
    EXPECT(xgEnemySpriteGet(data, sizeof(data), 3, &b) == 1 && b.vramX == 640 && b.sheetSize == 24);
    EXPECT(!xgEnemySpriteGet(data, sizeof(data), 4, &b));
    EXPECT(!xgEnemySpriteGet(data, sizeof(data), -1, &b));
    EXPECT(!xgEnemySpriteGet(data, sizeof(data), 1, NULL));
    EXPECT(!xgEnemySpriteCount(NULL, 0));
    EXPECT(!xgEnemySpriteCount(data, 55));
    put32(data + 36, 1); /* shared upload 1 does not exist yet */
    EXPECT(!xgEnemySpriteGet(data, sizeof(data), 2, &b));
    put32(data + 36, 0);
    put32(data + 168, 0xFFFFFFFF); /* malicious dimensions */
    EXPECT(!xgEnemySpriteGet(data, sizeof(data), 1, &b));
    put32(data + 168, 0x00010001);
    put32(data + 164, 0xFFFFFFFF); /* image offset */
    EXPECT(!xgEnemySpriteGet(data, sizeof(data), 1, &b));
    put32(data + 164, 8);
    put32(data + 160, 0xFFFFFFFF); /* column count */
    EXPECT(!xgEnemySpriteGet(data, sizeof(data), 1, &b));
    put32(data + 160, 1);
    put32(data + 24, 0xFFFFFFFF); /* sheet offset */
    EXPECT(!xgEnemySpriteGet(data, sizeof(data), 1, &b));
    put32(data + 24, 160);
    for (int size = 0; size < 174; size++) EXPECT(!xgEnemySpriteGet(data, size, 1, &b));
    EXPECT(xgEnemySpriteGet(data, sizeof(data), 1, &b) == 1);
    put32(data + 20, 55); /* control offset inside the table */
    EXPECT(!xgEnemySpriteGet(data, sizeof(data), 1, &b));
    put32(data + 20, 160); /* at the control end */
    EXPECT(!xgEnemySpriteGet(data, sizeof(data), 1, &b));
    put32(data + 20, 159); /* the last control byte */
    EXPECT(xgEnemySpriteGet(data, sizeof(data), 1, &b) == 1 && b.bundleOffset == 159 && b.bundleSize == 1);
    put32(data + 20, 72);
    put32(data + 24, 152); /* sheet inside the control data */
    EXPECT(!xgEnemySpriteGet(data, sizeof(data), 1, &b));
    sheet(data + 144, 1); /* the same with a well-formed sheet there */
    put32(data + 24, 144);
    EXPECT(!xgEnemySpriteGet(data, sizeof(data), 1, &b));
    memset(data + 144, 0, 16);
    put32(data + 24, 160);
    data[0] = 0; /* entity count: 1 to 8 */
    EXPECT(!xgEnemySpriteCount(data, sizeof(data)));
    data[0] = 9;
    EXPECT(!xgEnemySpriteCount(data, sizeof(data)));
    data[0] = 4;
    put32(data + 4, 55); /* control end inside the table */
    EXPECT(!xgEnemySpriteCount(data, sizeof(data)));
    put32(data + 4, 217); /* past the file */
    EXPECT(!xgEnemySpriteCount(data, sizeof(data)));
    put32(data + 4, 160);
    /* Every field is back as it was. */
    EXPECT(xgEnemySpriteGet(data, sizeof(data), 1, &b) == 1 && b.bundleOffset == 72 && b.bundleSize == 88);
    /* The VRAM wrap: the first upload (512, 3 columns) ends at exactly 0x2C0,
     * which is not past it, so the second goes there; that one ends past
     * 0x2C0, so the third goes to column 0. */
    uint8_t w[118] = {3, 3};
    int wrapSheets[] = {56, 90, 104};
    put32(w + 4, 56);
    for (int i = 0; i < 3; i++) {
        put32(w + 8 + 12 * i, (unsigned)(44 + 4 * i));
        put32(w + 12 + 12 * i, (unsigned)wrapSheets[i]);
    }
    sheet(w + 56, 3); sheet(w + 90, 1); sheet(w + 104, 1);
    EXPECT(xgEnemySpriteCount(w, sizeof(w)) == 3);
    EXPECT(xgEnemySpriteGet(w, sizeof(w), 0, &a) == 1 && a.vramX == 512 && a.sheetSize == 34);
    EXPECT(xgEnemySpriteGet(w, sizeof(w), 1, &a) == 1 && a.vramX == 704);
    EXPECT(xgEnemySpriteGet(w, sizeof(w), 2, &a) == 1 && a.vramX == 0);
    printf("enemy sprites: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
