#include "main/dialog.h"
#include "main/game_state.h"
#include "menu/menu.h"

void setupPartyCardLabels(MenuContext_1E08* p, u8 slot, u8 row, s32* xTable, s32* yTable, u8 variant);

enum { TPAGE = 0x123, CLUT_MODE0 = 0x234, CLUT_MODE1 = 0x345 };

GameState gameState;
s32 partyCardLabelGlyphs[18];
s32 infocardNameU[19], infocardNameV[19];
u16 textSpriteMode0 = CLUT_MODE0;
u16 textSpriteMode1 = CLUT_MODE1;

static MenuContext menuContext = { .m308_oddOrEven = 1 };
MenuContext* gMenuContext = &menuContext;
static MenuContext_1E08 card;

typedef struct {
    void* polys;
    s32 glyph, oddOrEven;
    s16 x, y;
    u16 scale;
} GlyphCall;

static GlyphCall glyphCalls[3];
static int glyphCallCount;
static int transparentCallCount, tpageCallCount, portraitCallCount;
static POLY_FT4* transparentPoly;
static struct {
    s32 type, blend, x, y;
} tpageCall;
static struct {
    POLY_FT4* poly;
    u16 x, y;
    u8 u, v;
    u16 w, h;
} portraitCall;

s32 setupStringInPolyFT4(struct Font* font, s32 glyph, void* polys, s32 oddOrEven, s16 x, s16 y, u16 scale) {
    (void)font;
    if (glyphCallCount < 3) {
        glyphCalls[glyphCallCount] = (GlyphCall){ polys, glyph, oddOrEven, x, y, scale };
    }
    glyphCallCount++;
    return 1;
}

void initMemoryCardTransparentPoly(POLY_FT4* poly) {
    transparentCallCount++;
    transparentPoly = poly;
}

u16 GetTPage(s32 type, s32 blend, s32 x, s32 y) {
    tpageCallCount++;
    tpageCall.type = type;
    tpageCall.blend = blend;
    tpageCall.x = x;
    tpageCall.y = y;
    return TPAGE;
}

void setupMenuPolyFT4(POLY_FT4* poly, u16 x, u16 y, u8 u, u8 v, u16 w, u16 h) {
    portraitCallCount++;
    portraitCall.poly = poly;
    portraitCall.x = x;
    portraitCall.y = y;
    portraitCall.u = u;
    portraitCall.v = v;
    portraitCall.w = w;
    portraitCall.h = h;
}

static int checks;
#include "test/check.h"

int main(void) {
    s32 xTable[17], yTable[17];
    for (int i = 0; i < 17; i++) {
        xTable[i] = 100 + 10 * i;
        yTable[i] = 20 + i;
    }
    for (int i = 0; i < 18; i++) {
        partyCardLabelGlyphs[i] = 0xFFFF;
    }
    partyCardLabelGlyphs[9 + 1] = 41;
    partyCardLabelGlyphs[9 + 7] = 77;
    infocardNameU[5] = 12;
    infocardNameV[5] = 34;

    const GlyphCall expected[] = {
        { &card.m0_polys[0], 41,    1, 110, 133, 0x1000 },
        { &card.m0_polys[2], 77,    1, 170, 139, 0x1000 },
        { card.m460_poly,    0x14D, 1, 190, 141, 0x1000 },
    };
    POLY_FT4* portrait = &card.m4B0_poly[1];
    const struct {
        int gearNumber;
        u16 clut;
    } cases[] = { { 3, CLUT_MODE0 }, { 2, CLUT_MODE1 } };

    for (int i = 0; i < 2; i++) {
        glyphCallCount = transparentCallCount = tpageCallCount = portraitCallCount = 0;
        card.mBE8_0Length = 1;
        portrait->tpage = 0;
        portrait->clut = 0;
        gameState.m26C_party[0].mA0_gearNum = cases[i].gearNumber;
        setupPartyCardLabels(&card, 0, 2, xTable, yTable, 1);

        CHECK(glyphCallCount == 3);
        for (int j = 0; j < 3; j++) {
            CHECK(glyphCalls[j].polys == expected[j].polys);
            CHECK(glyphCalls[j].glyph == expected[j].glyph);
            CHECK(glyphCalls[j].oddOrEven == expected[j].oddOrEven);
            CHECK(glyphCalls[j].x == expected[j].x);
            CHECK(glyphCalls[j].y == expected[j].y);
            CHECK(glyphCalls[j].scale == expected[j].scale);
        }
        CHECK(card.mBE8_0Length == 2);
        CHECK(transparentCallCount == 1);
        CHECK(transparentPoly == portrait);
        CHECK(tpageCallCount == 1);
        CHECK(tpageCall.type == 0);
        CHECK(tpageCall.blend == 0);
        CHECK(tpageCall.x == 0x180);
        CHECK(tpageCall.y == 0);
        CHECK(portrait->tpage == TPAGE);
        CHECK(portrait->clut == cases[i].clut);
        CHECK(portraitCallCount == 1);
        CHECK(portraitCall.poly == portrait);
        CHECK(portraitCall.x == 260);
        CHECK(portraitCall.y == 148);
        CHECK(portraitCall.u == 48);
        CHECK(portraitCall.v == 34);
        CHECK(portraitCall.w == 96);
        CHECK(portraitCall.h == 13);
    }

    printf("menupartylayouttest: %d checks passed\n", checks);
    return 0;
}
