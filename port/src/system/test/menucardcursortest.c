#include "menu/menu.h"

enum { CURSOR_COUNT = 4 };

s32 cardCursorStartX[CURSOR_COUNT] = { 17, 63, 121, 205 };
s32 cardCursorStartY[CURSOR_COUNT] = { 25, 94, 147, 183 };

static MenuContext_33C drawFlags;
static MenuContext_428 cardCursors;
static MenuContext menuContext = {
    .m33C_drawFlags = &drawFlags,
    .m428_cardCursors = &cardCursors,
};
MenuContext* gMenuContext = &menuContext;

static struct {
    struct Font* font;
    s32 glyph;
    void* polys;
    s32 parity;
    s16 x;
    s16 y;
    u16 scale;
} glyphCalls[CURSOR_COUNT];
static int glyphCallCount;

s32 setupStringInPolyFT4(struct Font* font, s32 glyph, void* polys, s32 parity,
                        s16 x, s16 y, u16 scale) {
    if (glyphCallCount < CURSOR_COUNT) {
        glyphCalls[glyphCallCount].font = font;
        glyphCalls[glyphCallCount].glyph = glyph;
        glyphCalls[glyphCallCount].polys = polys;
        glyphCalls[glyphCallCount].parity = parity;
        glyphCalls[glyphCallCount].x = x;
        glyphCalls[glyphCallCount].y = y;
        glyphCalls[glyphCallCount].scale = scale;
    }
    glyphCallCount++;
    return 0;
}

enum { MAX_DISPLAY_CALLS = 2 };
enum DisplayOp { DISPLAY_BOX, DISPLAY_GOLD, DISPLAY_TIME, DISPLAY_OP_COUNT };
typedef struct {
    enum DisplayOp op;
    s32 args[9];
} DisplayCall;

static struct DisplayLog {
    DisplayCall calls[MAX_DISPLAY_CALLS];
    int total;
    int counts[DISPLAY_OP_COUNT];
} display;

static void resetDisplayCalls(void) {
    display = (struct DisplayLog){0};
    glyphCallCount = 0;
}

static void recordDisplayCall(DisplayCall call) {
    if (display.total < MAX_DISPLAY_CALLS) {
        display.calls[display.total] = call;
    }
    display.total++;
    display.counts[call.op]++;
}

void iniMenuContext364And380(u8 index, u16 x, u16 y, u16 width, u16 height, u8 animate,
                             u8 transformDisabled, s32 arg7, u8 arg8) {
    recordDisplayCall((DisplayCall){
        DISPLAY_BOX, { index, x, y, width, height, animate, transformDisabled, arg7, arg8 }
    });
}

void updateGoldPolys(s32 x, s32 y) {
    recordDisplayCall((DisplayCall){ DISPLAY_GOLD, { x, y } });
}

void initMenuContext33C_playTime(s32 x, s32 y) {
    recordDisplayCall((DisplayCall){ DISPLAY_TIME, { x, y } });
}

static const u8 followSeed[CURSOR_COUNT] = { 2, 3, 4, 5 };
static const u8 paritySeed[CURSOR_COUNT] = { 6, 7, 8, 9 };

static void seedCase(u8 parity, u8 draw) {
    menuContext.m308_oddOrEven = parity;
    drawFlags.m2F_draw428 = draw;
    glyphCallCount = 0;
    for (int i = 0; i < CURSOR_COUNT; i++) {
        cardCursors.m144_followTile[i] = followSeed[i];
        cardCursors.m148_oddOrEven[i] = paritySeed[i];
    }
}

static int checks;
#include "test/check.h"

static int checkMode(u8 mode, u8 parity, u8 expectedDraw, int expectedCalls) {
    seedCase(parity, !expectedDraw);
    setupDraw428(mode);

    CHECK(drawFlags.m2F_draw428 == expectedDraw);
    CHECK(glyphCallCount == expectedCalls);
    for (int i = 0; i < CURSOR_COUNT; i++) {
        CHECK(cardCursors.m144_followTile[i] == (mode == 0 && i < 2 ? 1 : followSeed[i]));
        CHECK(cardCursors.m148_oddOrEven[i] == (i < expectedCalls ? parity : paritySeed[i]));
    }
    for (int i = 0; i < expectedCalls; i++) {
        CHECK(glyphCalls[i].font == menuContext.m2DC_font);
        CHECK(glyphCalls[i].glyph == 0x108);
        CHECK(glyphCalls[i].polys == cardCursors.m0_polys + i);
        CHECK(glyphCalls[i].parity == parity);
        CHECK(glyphCalls[i].x == (mode == 3 ? 0 : cardCursorStartX[i]));
        CHECK(glyphCalls[i].y == (mode == 3 ? 0 : cardCursorStartY[i]));
        CHECK(glyphCalls[i].scale == 0x800);
    }
    return 0;
}

static int checkDisplayCounts(int boxes, int gold, int time) {
    CHECK(display.counts[DISPLAY_BOX] == boxes);
    CHECK(display.counts[DISPLAY_GOLD] == gold);
    CHECK(display.counts[DISPLAY_TIME] == time);
    CHECK(glyphCallCount == 0);
    return 0;
}

static int checkBox(u8 index, u16 x, u16 y, u16 width) {
    const DisplayCall* box = &display.calls[0];
    CHECK(box->op == DISPLAY_BOX);
    CHECK(box->args[0] == index);
    CHECK(box->args[1] == x);
    CHECK(box->args[2] == y);
    CHECK(box->args[3] == width);
    CHECK(box->args[4] == 0x10);
    CHECK(box->args[5] == 0);
    CHECK(box->args[6] == 0);
    CHECK(box->args[7] == 4);
    CHECK(box->args[8] == 0);
    return 0;
}

static int checkGoldDisplay(void) {
    resetDisplayCalls();
    updateGoldDisplay();
    CHECK(checkDisplayCounts(1, 1, 0) == 0);
    CHECK(checkBox(0, 0xD4, 0xB2, 0x60) == 0);
    CHECK(display.calls[1].op == DISPLAY_GOLD);
    CHECK(display.calls[1].args[0] == 0xD8);
    CHECK(display.calls[1].args[1] == 0xB6);
    return 0;
}

static int checkPlayTime(void) {
    resetDisplayCalls();
    drawFlags.m6_drawPlayTime = 0;
    initMenuForPlaytime();
    CHECK(checkDisplayCounts(1, 0, 1) == 0);
    CHECK(checkBox(1, 0xCC, 0xC6, 0x50) == 0);
    CHECK(display.calls[1].op == DISPLAY_TIME);
    CHECK(display.calls[1].args[0] == 0xD0);
    CHECK(display.calls[1].args[1] == 0xCA);
    CHECK(drawFlags.m6_drawPlayTime == 1);

    resetDisplayCalls();
    drawFlags.m6_drawPlayTime = 0;
    drawMenuPlayTime();
    CHECK(checkDisplayCounts(0, 0, 0) == 0);
    CHECK(drawFlags.m6_drawPlayTime == 0);

    resetDisplayCalls();
    drawFlags.m6_drawPlayTime = 1;
    drawMenuPlayTime();
    CHECK(checkDisplayCounts(0, 0, 1) == 0);
    CHECK(display.calls[0].op == DISPLAY_TIME);
    CHECK(display.calls[0].args[0] == 0xD0);
    CHECK(display.calls[0].args[1] == 0xCA);
    CHECK(drawFlags.m6_drawPlayTime == 1);
    return 0;
}

int main(void) {
    for (u8 parity = 0; parity < 2; parity++) {
        CHECK(checkMode(0, parity, 1, CURSOR_COUNT) == 0);
        CHECK(checkMode(1, parity, 0, 0) == 0);
        CHECK(checkMode(2, parity, 0, CURSOR_COUNT) == 0);
        CHECK(checkMode(3, parity, 0, 1) == 0);

        seedCase(parity, 1);
        disableDraw428();
        CHECK(drawFlags.m2F_draw428 == 0);
    }
    CHECK(checkGoldDisplay() == 0);
    CHECK(checkPlayTime() == 0);
    printf("menucardcursortest: %d checks passed\n", checks);
    return 0;
}
