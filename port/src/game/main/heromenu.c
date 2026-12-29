/*
 * The menu mode with ready-made heroes (include/pc_heromenu.h): what
 * openFieldMenu (src/field/f_80078B5C.c) sets up around enterMenu, without a
 * field: the menu's shared data, the field's sound effects, whose sequence
 * the menus play, and behind them the picture of the game that waits. The
 * Gear shop stands in it with its Gears, for the parts that only it changes.
 */
#include "common.h"
#include "pc_heromenu.h"
#include "pc_retail_heap.h"
#include "pc_wide.h"
#include "psyq.h"
#include "main/filesystem.h"
#include "main/game_state.h"
#include "main/memory.h"
#include "main/menu.h"
#include "main/sound.h"

extern MenuContext* gMenuContext;
extern u8 menuToEnter;
extern u8 menuReturnState0;
extern u8 g_menuOpenArg;
extern u8 useDebugMenuList;
extern u8 gearSwitchDisabled;
extern u8 savedMenuSelectedEntry;
extern void* menuSharedResources;
extern void* fieldSeq;
DISPENV* GetDispEnv(DISPENV* env);
void enterMenu(void);
void softReboot(void);
void loadSequence(void*);
void unloadSequence(void*);

/* The files the field reads for its menus: the shared data (directory 0x10)
 * and the sequence with the sound effects (directory 4). */
enum { MENU_DIR = 0x10, MENU_SHARED = 1, FIELD_DIR = 4, FIELD_SOUNDS = 0xA8 };
/* The menus copy their backdrop from here each frame. The boot leaves this
 * part of VRAM alone. */
enum { BACK_X = 0x2C0, BACK_Y = 0x100, BACK_W = 0x140, BACK_H = 0xE0 };
enum { EQUIP_ENTRY = 5 }; /* of the main menu */
enum { MAIN_MENU = 0, GEAR_SHOP = 5 }; /* menuToEnter */
enum { SHOP_TABLE = 4096 }; /* the debug picker's, for the shop's Gears */

void pcHeroMenuBoot(void) {
    DISPENV shown;
    RECT rect;
    setRECT(&rect, BACK_X, BACK_Y, BACK_W, BACK_H);
    ClearImage(&rect, 0, 0, 0);
    GetDispEnv(&shown);
    if (!shown.isrgb24 && shown.disp.w == BACK_W) {
        rect = shown.disp;
        if (rect.h > BACK_H) rect.h = BACK_H; /* (the world map's is lower) */
        MoveImage(&rect, BACK_X, BACK_Y);
    }
    DrawSync(0);
    softReboot();
}

int pcHeroMenuDrawn(void) {
    if (gMenuContext == NULL) return 0;
    return pcHeroMenuShop() ? gMenuContext->m327_drawEnabled : gMenuContext->m2D8_frameCounter >= 2;
}

static void* load(s32 dir, s32 file, s32 fromTop) {
    void* data;
    setCurrentDirectory(dir, 0);
    data = allocateHeap(PC_HEAP_BYTES(getFileSizeAligned(file)), fromTop);
    readFile(file, data, 0, 0x80);
    waitReadCompletion(0);
    return data;
}

static void heroMenu(void) {
    const s32 shop = pcHeroMenuShop();
    s32 i;
    resetMemoryAllocStats(2, 0);
    fieldSeq = load(FIELD_DIR, FIELD_SOUNDS, 0);
    loadSequence(fieldSeq);
    waitForMusic(0x10);
    menuSharedResources = load(MENU_DIR, MENU_SHARED, 1);
    if (shop) {
        portResetModule("field_mecha");
        for (i = 0; i < 2; i++) {
            gearShopOrderingTables[i] = allocateHeap(PC_HEAP_OF(OTag, SHOP_TABLE * (s32)sizeof(OTag)), 0);
        }
    }
    portResetModule(shop ? "menu_gear_shop" : "menu");
    menuReturnState0 = 0;
    useDebugMenuList = 0;
    menuToEnter = shop ? GEAR_SHOP : MAIN_MENU;
    g_menuOpenArg = 0;
    gearSwitchDisabled = 1;
    savedMenuSelectedEntry = EQUIP_ENTRY;
    enterMenu();
    pcHeroMenuClosed();
    for (;;) {
        VSync(0); /* the kept game comes back at a vblank */
    }
}

void pcMenuMode(void) {
    if (pcHeroMenuOpen()) {
        heroMenu();
    } else {
        enterMenu();
    }
}
