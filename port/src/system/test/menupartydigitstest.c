#include <string.h>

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
} GlyphPlacement;

typedef struct {
    GlyphPlacement placement;
    const void* font;
    s32 oddOrEven;
    u16 scale;
} GlyphCall;

enum { MAX_GLYPH_CALLS = 9 };
static GlyphCall glyphCalls[MAX_GLYPH_CALLS];
static int glyphCallCount;

s32 setupStringInPolyFT4(struct Font* font, s32 glyph, void* polys, s32 oddOrEven, s16 x, s16 y, u16 scale) {
    if (glyphCallCount < MAX_GLYPH_CALLS) {
        glyphCalls[glyphCallCount] = (GlyphCall){ { polys, glyph, x, y }, font, oddOrEven, scale };
    }
    glyphCallCount++;
    return 1;
}

static int checks;
#include "test/check.h"

static int checkGlyphCalls(const GlyphPlacement* expected, int count) {
    CHECK(glyphCallCount == count);
    for (int i = 0; i < count; i++) {
        const GlyphCall* call = &glyphCalls[i];
        CHECK(call->placement.polys == expected[i].polys);
        CHECK(call->placement.glyph == expected[i].glyph);
        CHECK(call->placement.x == expected[i].x);
        CHECK(call->placement.y == expected[i].y);
        CHECK(call->font == menuContext.m2DC_font);
        CHECK(call->oddOrEven == menuContext.m308_oddOrEven);
        CHECK(call->scale == 0x1000);
    }
    return 0;
}

static int checkPlayTimeDigits(u32 ticks, const u32 expected[7]) {
    memset(menuContext.m2EC_playTime, 0xFF, sizeof(menuContext.m2EC_playTime));
    updatePlayTimeString(ticks);
    for (int i = 0; i < 7; i++) {
        CHECK(menuContext.m2EC_playTime[i] == expected[i]);
    }
    return 0;
}

static int checkPlayTime(void) {
    static const struct {
        u32 ticks;
        u32 digits[7];
    } carries[] = {
        {       59, { 0, 0, 0, 0, 0, 0, 0 } },
        {       60, { 0, 0, 0, 0, 0, 0, 1 } },
        {      599, { 0, 0, 0, 0, 0, 0, 9 } },
        {      600, { 0, 0, 0, 0, 0, 1, 0 } },
        {     3599, { 0, 0, 0, 0, 0, 5, 9 } },
        {     3600, { 0, 0, 0, 0, 1, 0, 0 } },
        {    35999, { 0, 0, 0, 0, 9, 5, 9 } },
        {    36000, { 0, 0, 0, 1, 0, 0, 0 } },
        {   215999, { 0, 0, 0, 5, 9, 5, 9 } },
        {   216000, { 0, 0, 1, 0, 0, 0, 0 } },
        {  2159999, { 0, 0, 9, 5, 9, 5, 9 } },
        {  2160000, { 0, 1, 0, 0, 0, 0, 0 } },
        { 21599999, { 0, 9, 9, 5, 9, 5, 9 } },
        { 21600000, { 1, 0, 0, 0, 0, 0, 0 } },
    };
    for (size_t i = 0; i < sizeof(carries) / sizeof(carries[0]); i++) {
        CHECK(checkPlayTimeDigits(carries[i].ticks, carries[i].digits) == 0);
    }

    /* Draw 123:45:56 on both buffers. Each destination is a row of two polygons. */
    enum { X = 37, Y = 53 };
    static MenuContext_344 playTime;
    static u32 fonts[2];
    const u32 digits[7] = { 1, 2, 3, 4, 5, 5, 6 };
    const GlyphPlacement expected[] = {
        { &playTime.m0_playTimePolys[0], digits[0], X,      Y },
        { &playTime.m0_playTimePolys[1], digits[1], X + 8,  Y },
        { &playTime.m0_playTimePolys[2], digits[2], X + 16, Y },
        { &playTime.m0_playTimePolys[3], digits[3], X + 32, Y },
        { &playTime.m0_playTimePolys[4], digits[4], X + 40, Y },
        { &playTime.m0_playTimePolys[5], digits[5], X + 56, Y },
        { &playTime.m0_playTimePolys[6], digits[6], X + 64, Y },
        { &playTime.m230_separators[0],  0xEE,      X + 24, Y },
        { &playTime.m230_separators[2],  0xEE,      X + 48, Y },
    };
    CHECK(checkPlayTimeDigits(26733360, digits) == 0);
    menuContext.m344_playTime = &playTime;
    for (int buffer = 0; buffer < 2; buffer++) {
        menuContext.m2DC_font = &fonts[buffer];
        menuContext.m308_oddOrEven = buffer;
        playTime.m370_oddOrEven = 1 - buffer;
        glyphCallCount = 0;
        initMenuContext33C_playTime(X, Y);

        CHECK(checkGlyphCalls(expected, 9) == 0);
        CHECK(menuContext.m308_oddOrEven == buffer);
        CHECK(playTime.m370_oddOrEven == buffer);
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

    const GlyphPlacement level[] = { { card.m500_polys, 7, 216, 142 } };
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

    const GlyphPlacement onFoot[] = {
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

    const GlyphPlacement inGear[] = {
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

    CHECK(checkPlayTime() == 0);
    printf("menupartydigitstest: %d checks passed\n", checks);
    return 0;
}
