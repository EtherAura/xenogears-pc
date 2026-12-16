#include "main/game_state.h"
#include "menu/menu.h"

void setupPartyCardLevel(MenuContext_1E08* p, u8 slot, u8 row, s32* xTable, s32* yTable);
void setupPartyCardHpMp(MenuContext_1E08* p, u8 slot, u8 row, s32* xTable, s32* yTable, u8 variant);

GameState gameState;
static MenuContext menuContext;
MenuContext* gMenuContext = &menuContext;
static MenuContext_1E08 card;

typedef struct {
    const void* polys;
    s32 glyph;
    s16 x, y;
} GlyphCall;

enum { MAX_GLYPH_CALLS = 9 };
static GlyphCall glyphCalls[MAX_GLYPH_CALLS];
static int glyphCallCount;

s32 setupStringInPolyFT4(struct Font* font, s32 glyph, void* polys, s32 oddOrEven, s16 x, s16 y, u16 scale) {
    (void)font;
    (void)oddOrEven;
    (void)scale;
    if (glyphCallCount < MAX_GLYPH_CALLS) {
        glyphCalls[glyphCallCount] = (GlyphCall){ polys, glyph, x, y };
    }
    glyphCallCount++;
    return 1;
}

static int checks;
#include "test/check.h"

static int checkGlyphCalls(const GlyphCall* expected, int count) {
    CHECK(glyphCallCount == count);
    for (int i = 0; i < count; i++) {
        CHECK(glyphCalls[i].polys == expected[i].polys);
        CHECK(glyphCalls[i].glyph == expected[i].glyph);
        CHECK(glyphCalls[i].x == expected[i].x);
        CHECK(glyphCalls[i].y == expected[i].y);
    }
    return 0;
}

int main(void) {
    enum { SLOT = 0, ROW = 2, GEAR = 2 };
    s32 xTable[17], yTable[17];
    for (int i = 0; i < 17; i++) {
        xTable[i] = 100 + 10 * i;
        yTable[i] = 20 + i;
    }

    gameState.m26C_party[SLOT].m62_Level = 7;
    gameState.m26C_party[SLOT].m63_Level2 = 42;
    card.mBE0_500Length = 2;
    card.mBE1_5F0Length = 3;
    setupPartyCardLevel(&card, SLOT, ROW, xTable, yTable);

    const GlyphCall level[] = { { card.m500_polys, 7, 216, 142 } };
    CHECK(checkGlyphCalls(level, 1) == 0);
    CHECK(card.mBE0_500Length == 1);
    CHECK(card.mBE1_5F0Length == 0);
    CHECK(menuContext.m31C_stringDisplayBuffer[6] == 255);
    CHECK(menuContext.m31C_stringDisplayBuffer[7] == 4);
    CHECK(menuContext.m31C_stringDisplayBuffer[8] == 2);

    gameState.m26C_party[SLOT].m4C_HP = 7;
    gameState.m26C_party[SLOT].m4E_MaxHP = 123;
    gameState.m26C_party[SLOT].m50_MP = 4;
    gameState.m26C_party[SLOT].m52_MaxMP = 9;
    glyphCallCount = 0;
    setupPartyCardHpMp(&card, SLOT, ROW, xTable, yTable, 0);

    const GlyphCall onFoot[] = {
        { card.m6E0_polys,     7, 236, 144 },
        { card.m870_polys,     1, 230, 145 },
        { card.m870_polys + 2, 2, 238, 145 },
        { card.m870_polys + 4, 3, 246, 145 },
        { card.mA00_polys,     4, 248, 146 },
        { card.mAF0_polys,     9, 250, 147 },
    };
    CHECK(checkGlyphCalls(onFoot, 6) == 0);
    CHECK(card.mBE2_6E0Length == 1);
    CHECK(card.mBE3_870Length == 3);
    CHECK(card.mBE4_A00Length == 1);
    CHECK(card.mBE5_AF0Length == 1);

    gameState.m26C_party[SLOT].mA0_gearNum = GEAR;
    gameState.m978_gears[GEAR].m60_hp = 4321;
    gameState.m978_gears[GEAR].m64_maxHp = 65432;
    card.mBE4_A00Length = 2;
    card.mBE5_AF0Length = 3;
    glyphCallCount = 0;
    setupPartyCardHpMp(&card, SLOT, ROW, xTable, yTable, 1);

    const GlyphCall inGear[] = {
        { card.m6E0_polys,     4, 228, 144 },
        { card.m6E0_polys + 2, 3, 236, 144 },
        { card.m6E0_polys + 4, 2, 244, 144 },
        { card.m6E0_polys + 6, 1, 252, 144 },
        { card.m870_polys,     6, 230, 145 },
        { card.m870_polys + 2, 5, 238, 145 },
        { card.m870_polys + 4, 4, 246, 145 },
        { card.m870_polys + 6, 3, 254, 145 },
        { card.m870_polys + 8, 2, 262, 145 },
    };
    CHECK(checkGlyphCalls(inGear, 9) == 0);
    CHECK(card.mBE2_6E0Length == 4);
    CHECK(card.mBE3_870Length == 5);
    CHECK(card.mBE4_A00Length == 2);
    CHECK(card.mBE5_AF0Length == 3);

    printf("menupartydigitstest: %d checks passed\n", checks);
    return 0;
}
