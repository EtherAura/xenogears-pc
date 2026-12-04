/* Exercise the native recipient picker with decoded input and synthetic state. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "main/dialog.h"
#include "main/game_state.h"
#include "main/memory.h"
#include "menu/menu.h"
#include "pc_perfectworks.h"
#include "pc_retail_heap.h"
#include "pc_state.h"

enum {
    ITEM_ID = 1, INVENTORY_SLOT = 1, TARGET_SLOT = 2, TARGET_ID = 5, CONTROL_ID = 3,
    WOUNDED_HP = 40, MAX_HP = 200, CONTROL_HP = 70,
    IDLE = 0, DOWN = 1, CONFIRM = 4, CANCEL = 5,
};

GameState gameState;
static MenuContext menu;
MenuContext* gMenuContext = &menu;
static MenuContext_33C drawFlags;
static MenuContext_428 cursors;
static MenuContext_42C itemMenu;
static MenuContext_43C scrollThumb;
static MenuContext_444 pointers[2];
static MenuUsableItem items[ITEM_ID + 1];
static MenuContext_330 itemData = { .m1C_usableItems = items };

/* The real mask helper reads this table. Only the three party bits are used. */
u16 menu2Bitmask[] = { 1, 2, 4 };
u8 g_menuOpenArg, partyCardsAllocated;
s32 partyCardLayoutX[3], partyCardLayoutY[3], gearCardLayoutX[3], gearCardLayoutY[3];
s32 saveGameMainMenuConfig5[8];
u8 listMenuLabelConfig[2][8];
u16 textSpriteMode0, textSpriteMode1;

static const char* scenario;
static const u8* inputs;
static size_t inputCount, nextInput;
static u8 idAfterConfirm, countAfterConfirm;
static int checks;
#define CHECK_DETAIL scenario
#include "test/check.h"

void __wrap_menuDraw(void) {
    if (nextInput == inputCount) {
        fprintf(stderr, "%s: input script exhausted at menuDraw frame %zu\n", scenario, nextInput + 1);
        exit(EXIT_FAILURE);
    }
    if (nextInput > 0 && inputs[nextInput - 1] == CONFIRM) {
        /* Observe depletion before setupItemMenuPage can normalize the slot. */
        idAfterConfirm = gameState.m2026_inventory0Ids[INVENTORY_SLOT];
        countAfterConfirm = gameState.m1F90_inventory0Counts[INVENTORY_SLOT];
    }
    menu.m325_menuButton = inputs[nextInput++];
}

/* Host storage for the picker's temporary presentation buffers. */
void* allocateHeap(s32 size, s32 flags) {
    void* storage = calloc(1, (size_t)size);
    if (storage == NULL) {
        fprintf(stderr, "%s: could not allocate %d bytes for menu presentation\n", scenario, size);
        exit(EXIT_FAILURE);
    }
    return storage;
}

s32 freeHeap(void* storage) {
    free(storage);
    return 0;
}

s32 pcHeapRequest(s32 nativeSize, s32 retailSize) { return nativeSize; }
s32 pcHeapRequestBytes(s32 size) { return size; }
s32 pcHeapRequestType(const char* name, s32 size) { return size; }
void* pcAllocTextImage(s32 size) { return allocateHeap(size, 0); }

/* Presentation and audio endpoints. */
static u8 emptyText[2];
u8* getUsableItemName(s32 id) { return emptyText; }
u8* getDialogParamPointer(u8* data, s32 id) { return emptyText; }
void decodeCharacterCodes(u16* codes, u8* out, u32 count) { out[0] = 0; }
s32 renderString(u8* text, u16* image, s16 width, s32 odd) { return 0; }
void LoadImage(RECT* rect, void* data) {}
s32 DrawSync(s32 mode) { return 0; }
void SetSemiTrans(void* poly, s32 enabled) {}
u16 GetTPage(s32 type, s32 blend, s32 x, s32 y) { return 0; }
void initMemoryCardTransparentPoly(POLY_FT4* poly) {}
void setupMenuPolyFT4(POLY_FT4* poly, u16 x, u16 y, u8 u, u8 v, u16 w, u16 h) {}
void countField33C_C(u8 count, u8* flags) {}
void updateMenuSelection2(s32 count, MenuContext_4E0* rows, void* unused, s32* xOffsets,
                          u8* flags, u8 sel, u8 base, u8 mode) {}
void setMenuPolyShadeMode(POLY_FT4* poly, u8 mode) {}
void setMenuBoxShadeMode(u8 box, u8 mode) {}
void setupPartyCard(MenuContext_1E08* card, u8 id, u8 row, s32* x, s32* y, u8 mode) {}
void __wrap_iniMenuContext364And380(u8 index, u16 x, u16 y, u16 width, u16 height,
                                   u8 animate, u8 transformDisabled, s32 arg7, u8 arg8) {}
void __wrap_processLoadSaveMenuSub7Sub0(u8 index) {}
void playSoundEffect(s32 id) {}

/* The fixture enters a fresh picker with no save or resume in progress. */
s32 pcResumeMenu(void) { return 0; }
void pcMenuKeep(s32 sub, s32 count, ...) {}
s32 pcMenuSafeId(s32 sub) { return sub; }
void pcSafePoint(s32 where) {}
void pcMenuTake(s32 sub, s32 count, ...) { abort(); }
void pcResumeDone(void) { abort(); }

/* The synthetic HP item has no stat-drive effect. */
int pcPerfectWorks(int feature) { abort(); }

static int runPicker(const char* name, const u8* script, size_t frames, u16 startHP,
                     u16 expectedHP, u8 expectedMask, u8 expectedId, u8 expectedCount) {
    scenario = name;
    inputs = script;
    inputCount = frames;
    nextInput = 0;
    idAfterConfirm = countAfterConfirm = 0xFF;

    memset(&gameState, 0, sizeof(gameState));
    memset(&cursors, 0, sizeof(cursors));
    memset(&itemMenu, 0, sizeof(itemMenu));
    memset(&scrollThumb, 0, sizeof(scrollThumb));
    memset(pointers, 0, sizeof(pointers));
    drawFlags = (MenuContext_33C){ .m30_partyMemberId = { CONTROL_ID, 0xFF, TARGET_ID } };
    menu = (MenuContext){
        .m330_itemData = &itemData,
        .m33C_drawFlags = &drawFlags,
        .m428_cardCursors = &cursors,
        .m42C_itemMenu = &itemMenu,
        .m43C_scrollBarThumb = &scrollThumb,
        .m444_pointerGlyphs = { &pointers[0], &pointers[1] },
    };
    items[ITEM_ID] = (MenuUsableItem){ .m6_flags = 0x80, .m8_amount = 1, .mA_flags = 0x8000 };
    gameState.m26C_party[TARGET_ID] = (GameStateCharacter){ .m4C_HP = startHP, .m4E_MaxHP = MAX_HP };
    gameState.m26C_party[CONTROL_ID] = (GameStateCharacter){ .m4C_HP = CONTROL_HP, .m4E_MaxHP = MAX_HP };
    gameState.m2026_inventory0Ids[INVENTORY_SLOT] = ITEM_ID;
    gameState.m1F90_inventory0Counts[INVENTORY_SLOT] = 1;

    u8 mask = useItemOnParty(0, INVENTORY_SLOT);
    CHECK(nextInput == inputCount);
    CHECK(mask == expectedMask);
    CHECK(gameState.m26C_party[TARGET_ID].m4C_HP == expectedHP);
    CHECK(gameState.m26C_party[CONTROL_ID].m4C_HP == CONTROL_HP);
    CHECK(gameState.m2026_inventory0Ids[INVENTORY_SLOT] == expectedId);
    CHECK(gameState.m1F90_inventory0Counts[INVENTORY_SLOT] == expectedCount);
    if (script[1] == CONFIRM) {
        CHECK(idAfterConfirm == expectedId);
        CHECK(countAfterConfirm == expectedCount);
    }
    return 0;
}

int main(void) {
    /* The last idle frame is cleanup. Exhaustion draws one extra loop frame. */
    static const u8 cancel[] = { DOWN, CANCEL, IDLE };
    static const u8 confirm[] = { DOWN, CONFIRM, IDLE, IDLE };
    static const u8 fullHP[] = { DOWN, CONFIRM, CANCEL, IDLE };

    if (runPicker("wounded recipient cancel", cancel, sizeof(cancel), WOUNDED_HP, WOUNDED_HP, 0, ITEM_ID, 1) ||
        runPicker("last item confirm", confirm, sizeof(confirm), WOUNDED_HP, 90, 1u << TARGET_SLOT, 0, 0) ||
        runPicker("full HP confirm then cancel", fullHP, sizeof(fullHP), MAX_HP, MAX_HP, 0, ITEM_ID, 1)) {
        return 1;
    }
    printf("menu item picker: %d checks passed\n", checks);
    return 0;
}
