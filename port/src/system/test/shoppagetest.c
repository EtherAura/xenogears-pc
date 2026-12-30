/* Drive both shops' list loops, row builders and previews with synthetic stock. */
#ifdef PLATFORM_PC
#include <stdlib.h>
#include <string.h>
#define MENU_FAMILY_OVERLAY
#include "menu/shop.h"
#include "main/dialog.h"
#include "main/game_state.h"
#include "main/memory.h"
#include "pc_gametext.h"
#include "pc_heromenu.h"
#include "pc_perfectworks.h"
#include "pc_pwrules.h"
#include "pc_state.h"
#include "system/gameplay.h"

u8 runShopBuyMenu(void);
void runShopSellMenu(s32 count, u8* ids, u8* counts, u8 category, u8 fromInventory, u8* kinds, u8 character);
s32 runGearShopBuyMenu(u8 group, u8 isPart);
void runGearShopSellMenu(s32 count, u8* ids, u8* counts, u8 category, u8 fromInventory, u8* kinds, u8 character);

enum List { SHOP_BUY, SHOP_SELL, GEAR_BUY, GEAR_SELL, PARTS };
enum { RIGHT = 0, DOWN = 1, CANCEL = 5, R1 = 9, L1 = 10, IDLE = 0xFF };
enum { STOCK = 20, GOLD = 1000, TRADE_IN = 7, OWNED = 5 };
static const char* const names[] = { "buy", "sell", "Gear buy", "Gear sell", "parts" };
static enum List list;
static int entries, online, frame, checks, failures;
#define CHECK_CONTEXT fprintf(stderr, "%s, %d entries, frame %d: ", names[list], entries, frame)
#include "test/check.h"

static MenuShop shop;
static MenuContext_330 items;
static MenuContext_350 mainMenu;
static MenuContext_33C flags;
static MenuContext menu;
MenuContext* gMenuContext = &menu;
GameState gameState;
s32 shopStockCount, gearShopStockCounts[5];
u16 shopOwnedCount, gearShopOwnedCount, textSpriteMode1;
u8 gearShopGearId, gearShopGearPilotIds[20];
s32 shopMemberColumnX[16], gearShopMemberColumnX[16];
s32 shopGoldNumberX, shopGoldNumberY, shopTotalNumberX, shopTotalNumberY, shopNewGoldNumberX, shopNewGoldNumberY;
s32 shopBuyTitleX[4], shopBuyTitleY[4], shopSellTitleX[2], shopSellTitleY[2];
u8 shopBuyTitleGlyphs[4], shopSellTitleGlyphs[2], shopBuyLabelConfig[2], gearShopBuyLabelConfig[2];
s32 shopSubMenuLabelOffsetsX[2], gearShopSubMenuLabelOffsetsX[2];

/* What the player sees just before pressing button. The amounts are for
 * entries 0, 1 and 9, so the last two share a row on different pages. */
struct Step {
    u8 button, row, first, amount0, amount1, amount9;
};
static const struct Step* script;
static int length, paging;
static int pointerRow, pointerFirst, thumbFirst, thumbCount, sounds;
static int gold, total, balance, tradeIn;

static int price(int id) { return 2 * (10 + id); }

static void checkFrame(void) {
    const struct Step* step = &script[frame];
    int first = paging ? step->first : 0;
    int next = paging && frame + 1 < length ? script[frame + 1].first : first;
    int selling = list == SHOP_SELL || list == GEAR_SELL;
    int selected = entries ? first + step->row + 1 : 0;
    int cost = 0;

    EXPECT(pointerFirst == first && pointerRow == step->row);
    EXPECT(thumbFirst == first && thumbCount == entries);
    EXPECT(sounds == (first != next));
    EXPECT(shop.m46A7_4430Enabled == (selected != 0));
    EXPECT(shop.m4430_label.m7E_stringWidth == selected);
    if (selling && selected) {
        EXPECT(shop.m46B5_44B0Enabled && shop.m44B0_label.m7E_stringWidth == price(selected) / 2);
    }
    for (int row = 0; row < 8; row++) {
        int index = first + row;
        int amount = index == 0 ? step->amount0 : index == 1 ? step->amount1 : index == 9 ? step->amount9 : 0;
        EXPECT(shop.m4684_labelEnabled[row] == (index < entries));
        if (index < entries) {
            EXPECT(shop.m3C30_labels[row].m7E_stringWidth == index + 1);
            EXPECT(shop.m4030_labels[row].m7E_stringWidth == (selling ? OWNED - amount : price(index + 1)));
        }
        EXPECT(shop.m468C_rowLength[row] == (amount ? 2 : 0));
        if (amount) EXPECT(shop.m1DB0_rows[row][1][0].u0 == amount);
    }
    if (list == PARTS) {
        if (selected) cost = price(selected);
        EXPECT(tradeIn == (selected ? TRADE_IN : 0));
    } else {
        cost = step->amount0 * price(1) + step->amount1 * price(2) + step->amount9 * price(10);
        if (selling) cost /= 2;
        EXPECT(tradeIn == 0);
    }
    EXPECT(gold == GOLD && total == cost);
    EXPECT(balance == GOLD + (selling ? cost : -cost) + tradeIn);
}

/* One input per list iteration. The opening animation makes extra menuDraw
 * calls within the first iteration. Check the finished display and sound
 * before the next iteration starts rebuilding the rows. */
void pcSafePoint(s32 where) {
    if (frame >= 0) checkFrame();
    if (++frame >= length) abort();
    pointerFirst = pointerRow = -1;
    sounds = 0;
}
void menuDraw(void) { menu.m325_menuButton = script[frame].button; }
void playMenuSoundEffect(u8 sound) {
    EXPECT(sound == 1);
    sounds++;
}
void updateMenuPointerGlyph(s32 row, s32 first, u8 mode, u8 slot) {
    pointerRow = row;
    pointerFirst = first;
}
void setupScrollBarThumb(s32 x, s32 y, s32 height, s32 count, s32 first) {
    thumbFirst = first;
    thumbCount = count;
}
int netplayActive(void) { return online; }

/* The ordinary shop sends the three numbers to the digit buffer in order.
 * The Gear shop passes them to its panel together with the trade-in. */
void fillStringDisplayBuffer(u32 value) {
    gold = total;
    total = balance;
    balance = value;
    memset(menu.m31C_stringDisplayBuffer, 0xFF, sizeof(menu.m31C_stringDisplayBuffer));
}
void setupGearShopPriceNumbers(u32 start, u32 cost, u32 left, u32 credit, u8 part) {
    gold = start;
    total = cost;
    balance = left;
    tradeIn = credit;
    EXPECT(part == (list == PARTS));
}

/* Give each name and preview a width equal to its ID, and each number
 * its value. Zero is the empty slot and the Gear's equipped armor. */
static u8* nameFor(s32 id) {
    static u8 name[2];
    EXPECT((id > 0 && id <= entries) || (id == 0 && (!entries || list == PARTS)));
    name[0] = id;
    return name;
}
u8* getAccessoryName(s32 id) { return nameFor(id); }
u8* getGearAccessoryName(s32 id) { return nameFor(id); }
u8* getDialogParamPointer(u8* table, s32 id) { return nameFor(id); }
u8* getWeaponName(s32 id) { abort(); }
u8* getGearWeaponName(s32 id) { abort(); }
u8* getUsableItemName(s32 id) { abort(); }
u8* pcGameTextItemDescription(u8* table, s32 index, s32 member) { abort(); }
void decodeCharacterCodes(u16* codes, u8* out, u32 count) {
    int value = 0;
    for (u32 i = 0; i < count; i++) {
        if (codes[i] != 0xC3) value = 10 * value + codes[i] - 0x10;
    }
    out[0] = value;
}
s32 renderString(u8* text, u16* image, s16 width, s32 odd) { return text[0]; }
s32 setupStringInPolyFT4(struct Font* font, s32 glyph, void* polys, s32 odd, s16 x, s16 y, u16 scale) {
    ((POLY_FT4*)polys)[odd].u0 = glyph;
    return 1;
}

static void play(enum List which, int count, int moves, const struct Step* steps, int size) {
    static MenuAccessoryStats accessories[STOCK + 1];
    static MenuGearAccessory gearAccessories[STOCK + 1];
    static MenuGearArmor armor[STOCK + 1];
    u8 ids[200] = {0}, counts[200] = {0};
    int group = which == PARTS ? 0 : 1;

    list = which;
    entries = count;
    paging = moves;
    script = steps;
    length = size;
    frame = -1;
    thumbFirst = thumbCount = -1;
    gold = total = balance = tradeIn = 0;
    gameState = (GameState){ .m1924_gold = GOLD };
    for (int i = 0; i < 11; i++) gameState.m26C_party[i].mA0_gearNum = 0xFF;
    shop = (MenuShop){0};
    flags = (MenuContext_33C){0};
    items = (MenuContext_330){ .m4_accessoryData = accessories, .m14_gearAccessories = gearAccessories,
                              .m10_gearArmors = armor };
    menu = (MenuContext){ .m330_itemData = &items, .m33C_drawFlags = &flags, .m350_mainMenu = &mainMenu,
                          .m450_shop = &shop };
    armor[0].m4_price = 2 * TRADE_IN;
    /* A sell list's limit is independent of what the shop has for sale. */
    shopStockCount = which == SHOP_BUY ? count : STOCK;
    gearShopStockCounts[group * 3] = which == GEAR_SELL ? STOCK : count;
    memset(menu.m1E60_shopItemKinds, 1, sizeof(menu.m1E60_shopItemKinds));
    for (int i = 0; i < count; i++) {
        int id = i + 1;
        accessories[id].m2_price = gearAccessories[id].m4_price = armor[id].m4_price = price(id);
        armor[id].m0_gearMask = 1;
        menu.m1E30_shopItemIds[i] = shop.m4720_stock[group * 3 * STOCK + i] = id;
        /* Sell lists filter a sparse inventory, including a completely empty one. */
        ids[2 * i + 1] = id;
        counts[2 * i + 1] = OWNED;
    }
    switch (which) {
    case SHOP_BUY: runShopBuyMenu(); break;
    case SHOP_SELL: runShopSellMenu(200, ids, counts, 1, 1, NULL, 0); break;
    case GEAR_SELL: runGearShopSellMenu(150, ids, counts, 3, 1, NULL, 0); break;
    case GEAR_BUY:
    case PARTS: runGearShopBuyMenu(group, which == PARTS); break;
    }
    EXPECT(frame == length - 1);
    if (frame >= 0) checkFrame();
    EXPECT(gameState.m1924_gold == GOLD);
}

static void pages(enum List which, int count, int moves) {
    int row = count ? 1 : 0;
    const struct Step steps[] = {
        { count ? DOWN : IDLE }, { R1, row, 0 }, { R1, row, 8 }, { R1, row, 12 },
        { L1, row, 12 }, { L1, row, 4 }, { L1, row, 0 }, { CANCEL, row, 0 }
    };
    play(which, count, moves, steps, sizeof(steps) / sizeof(steps[0]));
}

static void amounts(enum List which, int moves) {
    /* The final Right adds to entry 9 if paging worked, otherwise to entry 1. */
    int second = moves ? 2 : 3;
    int tenth = moves ? 1 : 0;
    const struct Step steps[] = {
        { RIGHT }, { DOWN, 0, 0, 1 }, { RIGHT, 1, 0, 1 }, { RIGHT, 1, 0, 1, 1 },
        { R1, 1, 0, 1, 2 }, { L1, 1, 8, 1, 2 }, { R1, 1, 0, 1, 2 },
        { RIGHT, 1, 8, 1, 2 }, { L1, 1, 8, 1, second, tenth }, { CANCEL, 1, 0, 1, second, tenth }
    };
    play(which, STOCK, moves, steps, sizeof(steps) / sizeof(steps[0]));
}

static void allLists(int moves) {
    for (int i = SHOP_BUY; i <= PARTS; i++) {
        pages(i, STOCK, moves);
        pages(i, 6, 0);
        pages(i, 0, 0);
        if (i != PARTS) amounts(i, moves);
    }
}

int main(void) {
    CHECK(!pcGameplayEquipPagesSetting() && !pcGameplayEquipPages());
    allLists(0);
    pcGameplaySetEquipPages(1);
    CHECK(pcGameplayEquipPagesSetting() && pcGameplayEquipPages());
    allLists(1);
    online = 1;
    CHECK(pcGameplayEquipPagesSetting() && !pcGameplayEquipPages());
    allLists(0);
    online = 0;
    pcGameplaySetEquipPages(0);
    printf("shop pages: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}

/* Presentation and unused branches of the two overlays. */
static u16 image[0x618 / sizeof(u16)];
void* allocateHeap(s32 size, s32 flags) { return image; }
void* pcAllocTextImage(s32 size) { return image; }
s32 freeHeap(void* ptr) { return 0; }
void LoadImage(RECT* rect, void* data) {}
void SetShadeTex(void* p, s32 tge) {}
s32 DrawSync(s32 mode) { return 0; }
void initMemoryCardPolyVerts(SVECTOR* v, u16 x, u16 y, u16 w, u16 h) {}
void setupMenuPolyFT4(POLY_FT4* p, u16 x, u16 y, u8 u, u8 v, u16 w, u16 h) {}
void initMenuContext_1DE0(MenuContext_4E0* label, s32 index, s32 startY, u8 mode) {}
void iniMenuContext364And380(u8 index, u16 x, u16 y, u16 w, u16 h, u8 animate, u8 disabled, s32 arg7, u8 arg8) {}
void allocMenuPointerGlyph(u8 mode) {}
void setMenuLabelsEnabled(u8 show, u8 count, MenuContext_4E0* labels, void* config, u8* enabled) {}
void updateMenuSelection2(u8 count, MenuContext_4E0* labels, void* config, s32* x, u8* enabled, u8 sel, u8 base, u8 mode) {}
void gear_updateMenuSelection2(s32 count, MenuContext_4E0* labels, void* config, s32* x, u8* enabled, u8 sel, u8 base, u8 mode) {}
void j_setupMenuContext4E0(u8 count, MenuContext_4E0* labels, void* config, u8* enabled) {}
void gear_showShopPartyMembers(void) {}
void gear_setupShopSellTitle(void) {}
void gear_setupShopTotalNumber(u32 value, u8 mode) {}
void gear_clearShopScreen(u8 mode) {}
void setupGearShopTitle(u8 part) {}
void countField33C_C(u8 count, u8* arr) {}
void processLoadSaveMenuSub1(void) {}
void processLoadSaveMenuSub7Sub0(u8 index) {}
void setupDraw428(u8 mode) {}
void disableDraw428(void) {}
u8 askYesNoQuestion(u8 message, u8 selector, u8 mode) { return 1; }
u16 getMenuBitMask(u8 bit) { return 1u << bit; }
u16 menu2CheckBitmask(u16 mask, u8 bit) { return mask & (1u << bit); }
u32 menu2CheckBitmask32(u32 mask, u8 bit) { return mask & (1u << bit); }
u16 getGearsEquippingPart(u8 id, u8 kind) { return 0; }
int pcHeroMenuOpen(void) { return 0; }
int pcHeroShopList(int gear, int kind, u8* ids, u8* kinds) { abort(); }
int pcPerfectWorks(int feature) { return 0; }
int pcPerfectWorksFixes(void) { return 0; }
s32 pcPwGearArmour(MenuGearAccessory* acc, s32 ether) { abort(); }
void pcPwDeathblowerPart(GameStateGear* gear, u16* abilities, MenuGearAccessory* acc) { abort(); }
s32 pcResumeMenu(void) { return 0; }
s32 pcMenuSafeId(s32 sub) { return sub; }
void pcMenuKeep(s32 sub, s32 count, ...) {}
void pcMenuTake(s32 sub, s32 count, ...) { abort(); }
void pcResumeDone(void) { abort(); }
#endif
