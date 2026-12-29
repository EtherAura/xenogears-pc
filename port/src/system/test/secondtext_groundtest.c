/* The game's window without its letters (system/secondtext_ground.c), with a made-up window and video memory. */
#include <string.h>

#include "common.h"
#include "main/dialog.h"
#include "system/secondtext_ground.h"

static int checks, failures;
#include "test/check.h"

enum { W = 60, H = 40, X = 100, Y = 50 };

static uint16_t vram[512][1024];
static uint8_t flat[W * H];
static uint8_t (*const mask)[W] = (uint8_t (*)[W])flat;
static DialogWindow18Line line[2];
static DialogWindow18 window;

static void texel(int x, int y, int value) {
    vram[y][x / 4] = (uint16_t)((vram[y][x / 4] & ~(15 << x % 4 * 4)) | value << x % 4 * 4);
}

static int covered(void) {
    int n = 0;
    for (int i = 0; i < W * H; i++) n += flat[i];
    return n;
}

static void letters(void) {
    secondGroundLetters(NULL, vram[0], X, Y, W, H, flat);
    EXPECT(covered() == 0);
    /* Both lines' images lie in one place: the even line's palette sees the lower two bits, the odd one's the upper. */
    for (int i = 0; i < 16; i++) {
        vram[480][32 + i] = i & 3 ? 0x7FFF : 0;
        vram[481][32 + i] = i >> 2 ? 0x7FFF : 0;
    }
    window.m4_x = X + 4, window.m6_y = Y + 3;
    window.mC_height = 2, window.m14_lineHeight = 14;
    window.m28_perLineBuffer = line;
    for (int i = 0; i < 2; i++) {
        line[i].m50_rect = (RECT){640, 300, 16, 13};
        line[i].m58_widthDiv4 = 5;
        line[i].m5E_clut = (u16)((480 + i) << 6 | 2);
    }
    texel(640 * 4 + 7, 300, 1);       /* the even line's */
    texel(640 * 4 + 9, 312, 8);       /* the odd line's, its last row */
    texel(640 * 4 + 11, 305, 5);      /* both */
    texel(640 * 4 + 21, 305, 5);      /* printed no more: past the line's width */
    texel(640 * 4 + 12, 313, 5);      /* below the letters */
    secondGroundLetters(&window, vram[0], X, Y, W, H, flat);
    EXPECTF(covered() == 4, "%d", covered());
    EXPECT(mask[3][11] && mask[8][15]);        /* the first row's */
    EXPECT(mask[17 + 12][13] && mask[22][15]); /* the second row's */
    /* Scrolled by one: the lines have changed places, and what was set stays. */
    window.m16_firstLine = 1;
    secondGroundLetters(&window, vram[0], X, Y, W, H, flat);
    EXPECTF(covered() == 6, "%d", covered());
    EXPECT(mask[3 + 12][13] && mask[17][11]);
    /* A box that begins inside the letters, and ends there. */
    memset(flat, 0, sizeof flat);
    window.m16_firstLine = 0;
    secondGroundLetters(&window, vram[0], X + 12, Y + 5, W, H, flat);
    EXPECT(covered() == 3 && mask[3][3] && mask[24][1] && mask[17][3]);
    memset(flat, 0, sizeof flat);
    secondGroundLetters(&window, vram[0], X, Y, 14, 10, flat); /* as one of 14 * 10 */
    EXPECT(covered() == 1 && flat[3 * 14 + 11]);
    memset(flat, 0, sizeof flat);
    window.mC_height = 0;
    secondGroundLetters(&window, vram[0], X, Y, W, H, flat);
    EXPECT(covered() == 0);
}

static void boxes(void) {
    memset(flat, 0, sizeof flat);
    secondGroundBox(2, 3, 5, 7, W, H, flat);
    EXPECT(covered() == 12 && mask[3][2] && mask[6][4] && !mask[7][4] && !mask[6][5]);
    secondGroundWiden(mask[0], W, H);
    EXPECT(covered() == 30 && mask[2][1] && mask[7][5] && !mask[1][1] && !mask[8][5]);
    memset(flat, 0, sizeof flat);
    secondGroundBox(-9, -9, 1, 2, W, H, flat);
    secondGroundBox(W - 1, H - 1, W + 9, H + 9, W, H, flat);
    EXPECT(covered() == 3 && mask[1][0] && mask[H - 1][W - 1]);
    secondGroundWiden(mask[0], W, H); /* at the corners */
    EXPECT(covered() == 6 + 4);
    secondGroundBox(W, 0, W + 4, H, W, H, flat);
    secondGroundBox(-4, 0, 0, H, W, H, flat);
    secondGroundBox(9, 9, 9, 12, W, H, flat);
    EXPECT(covered() == 6 + 4);
}

static void fill(void) {
    static uint32_t px[H][W];
    /* A ground that grows brighter to the right, with white letters on it. */
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) px[y][x] = 0xFF000000u | (uint32_t)(x * 4) << 16 | 40u << 8 | (uint32_t)x;
    }
    memset(flat, 0, sizeof flat);
    secondGroundBox(10, 10, 15, 24, W, H, flat);
    for (int i = 0; i < W * H; i++) {
        if (flat[i]) px[i / W][i % W] = 0xFFFFFFFFu;
    }
    EXPECT(secondGroundFill(px[0], mask[0], W, H));
    int far = 0;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            const int red = (int)(px[y][x] & 0xFF), off = red > x ? red - x : x - red;
            if (off > far) far = off;
            EXPECT(px[y][x] >> 24 == 0xFF && (px[y][x] >> 8 & 0xFF) == 40);
            if (!mask[y][x]) EXPECT(off == 0 && (px[y][x] >> 16 & 0xFF) == (uint32_t)x * 4);
        }
    }
    EXPECTF(far <= 2, "%d", far); /* near to what was there */
    EXPECT((px[16][10] & 0xFF) < (px[16][14] & 0xFF)); /* from both sides */
    /* Nothing covered: nothing changes. All covered: nothing to take a colour from. */
    static uint32_t before[H][W];
    memcpy(before, px, sizeof px);
    memset(flat, 0, sizeof flat);
    EXPECT(secondGroundFill(px[0], mask[0], W, H) && !memcmp(before, px, sizeof px));
    memset(flat, 1, sizeof flat);
    EXPECT(!secondGroundFill(px[0], mask[0], W, H));
}

/* The whole of it: a window whose "go on" sign stands half on the frame's right side. */
static void whole(void) {
    enum { FRAME = 40, OUT = 50 }; /* the frame's line; what is beside the window */
    static uint32_t px[H * W];
    SecondWindow w = {.left = X + 3, .top = Y, .right = X + FRAME, .bottom = Y + 30, .text = &window, .moved = 3,
                      .mark = {{X + FRAME - 4, Y + 10, X + FRAME + 8, Y + 18}}};
    int width, height;
    secondGroundSize(&w, &width, &height);
    EXPECT(width == FRAME + 9 - 3 && height == 30);
    window.mC_height = 2, window.m16_firstLine = 0;
    for (int at = 0; at < width * height; at++) {
        const int x = at % width + 3, y = at / width;
        px[at] = x < FRAME ? 0xFF203040u : x < FRAME + 2 ? 0xFFEFEFEFu : 0xFF000000u | (uint32_t)y;
        const int side = abs(x - (FRAME - 4 + 5));
        if (y >= 10 && y < (side ? 17 - side : 18)) px[at] = 0xFF0000FFu; /* the sign, a triangle that points down */
        if (y == 17 && x == FRAME + 4) px[at] = 0xFFABCDEFu;              /* beside its point: the scene's */
        if (y == 3 && x == 14) px[at] = 0xFFFFFFFFu;                                     /* a letter */
        if (x >= FRAME + 6) px[at] = 0;                                                  /* past the picture's edge */
    }
    EXPECT(secondGroundMake(&w, vram[0], px, flat, width, height));
    int wrong = 0, sign = 0;
    for (int at = 0; at < width * height; at++) {
        const int x = at % width + 3, y = at / width;
        uint32_t want = x < FRAME ? 0xFF203040u : x < FRAME + 2 ? 0xFFEFEFEFu : x < FRAME + 6 ? 0xFF000000u | (uint32_t)y : 0;
        if (y == 17 && x == FRAME + 4) want = 0xFFABCDEFu;
        wrong += px[at] != want;
        sign += flat[at] && x >= FRAME;
    }
    EXPECTF(wrong == 0, "%d", wrong);
    EXPECTF(sign == 8 + 10 + 8 + 7 + 6 + 5, "%d", sign); /* a pixel more on every side */
    EXPECT(flat[3 * width + 11] && flat[12 * width + FRAME - 3 - 4] && !flat[3 * width + 20]); /* the text moved by three */
    memset(&w.mark, 0, sizeof w.mark);
    secondGroundSize(&w, &width, &height);
    EXPECT(width == FRAME - 3);
    w.right = w.left;
    EXPECT(!secondGroundMake(&w, vram[0], px, flat, 0, 30));

    /* The hand: its picture's texels through its palette, the clear ones left out. */
    static uint32_t hand[8 * 12];
    w.hand.w = 8, w.hand.h = 12;
    w.hand.page[0] = 0xA00 + 32, w.hand.page[1] = 0x100 + 48, w.hand.clut[0] = 0x100, w.hand.clut[1] = 0xF6;
    texel(0xA00 + 32 + 5, 0x100 + 48 + 11, 7);
    vram[0xF6][0x107] = 0x7C1F;
    secondGroundHand(&w, vram[0], hand);
    for (int i = 0; i < 8 * 12; i++) EXPECT(hand[i] == (i == 11 * 8 + 5 ? 0xFFFF00FFu : 0));
}

/* The screen's picture, at the game's size and four times as large, with a wide one's sides. */
static void picture(int n) {
    enum { PW = 20, PH = 12, SIDE = 3, TOP = 1 };
    static uint32_t px[PW * 4 * PH * 4], before[PW * 4 * PH * 4], box[8 * 6];
    static uint8_t some[8 * 6];
    DisplayPicture p = {.w = PW * n, .h = PH * n, .n = n, .left = SIDE, .top = TOP, .px = px};
    for (int i = 0; i < p.w * p.h; i++) px[i] = 0x01000000u | (uint32_t)(i / p.w / n) << 8 | (uint32_t)(i % p.w / n * 4);
    memcpy(before, px, sizeof px);
    memset(some, 0, sizeof some);
    secondGroundTake(&p, -4, 2, 8, 6, box);
    int wrong = 0;
    for (int at = 0; at < 8 * 6; at++) {
        const int x = at % 8 - 4 + SIDE, y = at / 8 + 2 + TOP;
        wrong += box[at] != (x < 0 ? 0 : 0xFF000000u | (uint32_t)y << 8 | (uint32_t)(x * 4));
    }
    EXPECTF(wrong == 0, "n %d: %d", n, wrong);
    secondGroundPut(&p, -4, 2, 8, 6, box, some);
    EXPECT(!memcmp(px, before, sizeof px)); /* nothing covered, nothing changed */
    memset(some, 1, sizeof some);
    box[2 * 8 + 5] = 0xFFFFFFFFu;
    secondGroundPut(&p, -4, 2, 8, 6, box, some);
    int off = 0, changed = 0;
    for (int i = 0; i < p.w * p.h; i++) {
        const int x = i % p.w / n, y = i / p.w / n, bx = x + 4 - SIDE, by = y - 2 - TOP;
        if (bx < 0 || bx >= 8 || by < 0 || by >= 6) {
            changed += px[i] != before[i];
        } else if (bx == 5 && by == 2) {
            off += px[i] != 0xFFFFFFFFu; /* a hard edge stays one */
        } else {
            const int by4 = (int)(px[i] & 0xFF) - x * 4;
            off += by4 > 2 || by4 < -2 || px[i] >> 24 != 0xFF || (n == 1 && by4 != 0); /* shades run into one another */
        }
    }
    EXPECTF(off == 0 && changed == 0, "n %d: %d, %d", n, off, changed);
    /* Letters: two pixels, the first one clear; past the box and the picture nothing. */
    static const uint32_t letter[2 * 3] = {0, 0xFF112233u, 0xFF445566u, 0, 0, 0xFF778899u};
    memcpy(px, before, sizeof px);
    secondGroundDraw(&p, (5 + SIDE) * n, (4 + TOP) * n, n, letter, 2, 2, 3, 0, 0, 40, 6);
    changed = off = 0;
    for (int i = 0; i < p.w * p.h; i++) {
        const int x = i % p.w / n - SIDE, y = i / p.w / n - TOP;
        const uint32_t want = x == 6 && y == 4 ? 0xFF112233u : x == 5 && y == 5 ? 0xFF445566u : before[i];
        off += px[i] != want;
        changed += px[i] != before[i];
    }
    EXPECTF(off == 0 && changed == 2 * n * n, "n %d: %d, %d", n, off, changed);
    secondGroundDraw(&p, -n, -n, n, letter, 2, 2, 3, -40, -40, 40, 40);
    secondGroundDraw(&p, p.w - n, p.h - n, n, letter, 2, 2, 3, -40, -40, 40, 40);
    EXPECT(px[0] == before[0] && px[(size_t)n * p.w] == 0xFF778899u && px[p.w * p.h - 1] == before[p.w * p.h - 1]);
}

int main(void) {
    picture(1);
    picture(4);
    letters();
    boxes();
    fill();
    whole();
    printf("secondtext_groundtest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
