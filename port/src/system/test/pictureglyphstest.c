/* Exercise the real list builders with the maximum number of pieces in a picture-pack glyph. */
#ifdef PLATFORM_PC
#include "battle/battle.h"
#define MENU_FAMILY_OVERLAY
#include "menu/shop.h"
#include "test/check.h"

static int checks, failures;
static MenuContext menu;
static MenuShop shop;
MenuContext* gMenuContext = &menu;
s32 shopBuyTitleX[4], shopBuyTitleY[4], shopSellTitleX[2], shopSellTitleY[2];
u8 shopBuyTitleGlyphs[4], shopSellTitleGlyphs[2];
s32 gearShopTitleX[8], gearShopTitleY[8], gearShopSellTitleX[2], gearShopSellTitleY[2];
u8 gearShopTitleGlyphs[8], gearShopSellTitleGlyphs[2];
void setupShopBuyTitle(void);
void setupShopSellTitle(void);
void setupGearShopTitle(u8 row);
void gear_setupShopSellTitle(void);

static sBattleVar0 battle;
static sBattleVar1 flags;
static sBattleVar0_a230 panel;
sBattleVar0* battleVar0 = &battle;
sBattleVar1* battleVar1 = &flags;
BattleBss_800CCB04 D_800CCB04;
void* battleFont;
u8 comboMenuMoveGlyphs[16];
s32 comboMenuMoveGlyphX[16], comboMenuMoveGlyphY[16];
void setupComboMenuMoveGlyphs(u8 entity, u8* moves);
void drawItemMenuScrollTrack(void);
void SetPolyG4(void* p) {}
void SetPolyF4(void* p) {}

static int pieces, calls, unsafe;
static POLY_FT4 (*first)[2];

static int glyph(POLY_FT4 (*out)[2], int odd) {
    /* Catch the old short destination without actually writing beyond it. */
    if (pieces == 64 && (out == shop.m5A0_textPolys || out == battle.m1E68_menuGlyphs2)) {
        unsafe++;
        return 0;
    }
    if (calls == 0) first = out;
    EXPECT(out == first + calls * pieces);
    for (int i = 0; i < pieces; i++) out[i][odd].x0 = calls * pieces + i + 1;
    calls++;
    return pieces;
}

s32 setupStringInPolyFT4(struct Font* f, s32 id, void* p, s32 odd, s16 x, s16 y, u16 scale) {
    return glyph(p, odd);
}
s32 battleSetupStringInPolyFT4Large(s32 id, POLY_FT4 (*p)[2], s16 x, s16 y) {
    return glyph(p, D_800CCB04.m30_battleOddOrEven);
}
s32 initMenuTiles6Sub(struct Font* f, s32 id, POLY_FT4 (*p)[2], s32 odd, s16 x, s16 y, u16 scale, u8 fx, u8 fy) {
    return glyph(p, odd);
}

int main(void) {
    u8 moves[7] = {0};
    battle.mA230_menuPanel = &panel;
    menu.m450_shop = &shop;
    for (int which = 0; which < 6; which++) {
        int count = which < 2 ? 16 : (which % 2 ? 2 : 4);
        POLY_FT4 (*saved)[2] = which < 2 ? battle.m1E68_menuGlyphs2 : shop.m5A0_textPolys;
        for (int odd = 0; odd < 2; odd++) {
            menu.m308_oddOrEven = D_800CCB04.m30_battleOddOrEven = odd;
            for (int large = 1; large >= 0; large--) {
                pieces = large ? 64 : 1;
                calls = unsafe = 0;
                saved[0][1 - odd].x0 = -1;
                switch (which) {
                case 0: setupComboMenuMoveGlyphs(0, moves); break;
                case 1: drawItemMenuScrollTrack(); break;
                case 2: setupShopBuyTitle(); break;
                case 3: setupShopSellTitle(); break;
                case 4: setupGearShopTitle(1); break;
                case 5: gear_setupShopSellTitle(); break;
                }
                EXPECTF(!unsafe && calls == count, "list %d, %d pieces per glyph", which, pieces);
                if (unsafe || calls != count) continue;
                EXPECT((which < 2 ? flags.mFC_countOF1E68 : shop.m46AB_textLength) == (pieces == 1 ? count : 0));
                EXPECT(saved[0][1 - odd].x0 == -1);
                POLY_FT4 (*list)[2] = pieces == 1 ? saved : first;
                EXPECT(list[0][odd].x0 == 1 && list[count * pieces - 1][odd].x0 == count * pieces);
            }
        }
    }
    printf("pictureglyphstest: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
#endif
