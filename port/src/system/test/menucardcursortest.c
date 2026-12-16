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
    printf("menucardcursortest: %d checks passed\n", checks);
    return 0;
}
