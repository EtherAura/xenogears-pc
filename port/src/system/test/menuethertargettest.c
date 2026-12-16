/* Exercise single-target Ether navigation and exit with a gap in the party. */
#include <stddef.h>
#include <stdlib.h>
#include "main/dialog.h"
#include "main/game_state.h"
#include "main/memory.h"
#include "menu/menu.h"
#include "pc_retail_heap.h"

enum {
    CASTER_ID = 3, RECIPIENT_ID = 5, ETHER_ID = 1,
    MAX_HP = 100, START_MP = 14, MP_COST = 7,
    NEXT_TARGET = 1, IDLE = 0, CONFIRM = 4, CANCEL = 5, NO_BUTTON = 0xFF,
    ETHER_ENTRY_BASE = 0x370, ETHER_ENTRY_SIZE = 0x28,
};

static struct EtherTable {
    MenuEtherData base[ETHER_ENTRY_BASE / sizeof(MenuEtherData)];
    MenuEtherEntry entries[12];
} etherTable = {
    .base = { [ETHER_ID] = { .m11_power = 4 } },
    .entries = { [ETHER_ID] = { .m0_flags = 0, .m13_cost = MP_COST } },
};
_Static_assert(offsetof(struct EtherTable, entries) == ETHER_ENTRY_BASE, "Ether entry base");
_Static_assert(sizeof(MenuEtherEntry) == ETHER_ENTRY_SIZE, "Ether entry stride");

void useEtherOnParty(u8 slot, s32 cursor, u8 mode);

GameState gameState;
static MenuContext menu;
MenuContext* gMenuContext = &menu;
static MenuContext_330 itemData;
static MenuContext_33C drawFlags;
static MenuContext_428 cursors;
static MenuContext_430 etherMenu;
static MenuContext_444 pointerGlyph;

/* Party masks and neutral presentation tables for the linked menu routines. */
u16 menu2Bitmask[] = { 1, 2, 4 };
u16 menu2BitmaskMsbFirst[14] = { [ETHER_ID] = 0x4000 };
u16 menuUsableEtherMask[11] = { [CASTER_ID] = 1 << ETHER_ID };
u8 partyCardsAllocated;
s32 partyCardLayoutX[3], partyCardLayoutY[3], gearCardLayoutX[3], gearCardLayoutY[3];
s32 etherListValueX[14], etherListValueY[14], saveGameMainMenuConfig5[8];
s32 characterNameLabelX[3], characterNameLabelY[3], infocardNameU[19], infocardNameV[19];
u8 listMenuLabelConfig[2][8];
u16 textSpriteMode0, textSpriteMode1;

static const char* scenario;
static const u8* inputs;
static size_t inputCount, nextInput;
static unsigned soundCalls, closeCalls;
static u8 closedBox;
static int checks;
static int failures;
#define CHECK_DETAIL scenario
#include "test/check.h"

void __wrap_menuDraw(void) {
    if (nextInput >= inputCount) {
        fprintf(stderr, "%s: unexpected draw after %zu scripted frames\n", scenario, inputCount);
        exit(EXIT_FAILURE);
    }
    if (nextInput == 2) {
        /* The idle tick has run, and Confirm or Cancel has yet to be delivered. */
        EXPECT(cursors.m140_enabled[0] == 0);
        EXPECT(cursors.m140_enabled[1] == 0);
        EXPECT(cursors.m140_enabled[2] == 1);
        EXPECT(drawFlags.m46_draw1E08 == 1);
        EXPECT(partyCardsAllocated == 1);
    }
    menu.m325_menuButton = inputs[nextInput++];
}

void __wrap_playMenuSoundEffect(u8 id) {
    soundCalls++;
}

/* Host storage and presentation endpoints used by the native redraw. */
void* allocateHeap(s32 size, s32 flags) {
    void* storage = calloc(1, (size_t)size);
    if (storage == NULL) {
        fprintf(stderr, "%s: failed to allocate %d bytes for menu presentation\n", scenario, size);
        exit(EXIT_FAILURE);
    }
    return storage;
}
s32 freeHeap(void* storage) { free(storage); return 0; }
s32 pcHeapRequest(s32 nativeSize, s32 retailSize) { return nativeSize; }
s32 pcHeapRequestBytes(s32 size) { return size; }
s32 pcHeapRequestType(const char* name, s32 size) { return size; }
void* pcAllocTextImage(s32 size) { return allocateHeap(size, 0); }

static u8 emptyText[2];
u8* drawCircleMenuChi_updateSub0Sub1(s32 index) { return emptyText; }
u8* drawCircleMenuChi_updateSub0Sub2(s32 index) { return emptyText; }
u8* getGearFuelAbilityName(s32 index) { return emptyText; }
u8* getDialogParamPointer(u8* data, s32 index) { return emptyText; }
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

void __wrap_processLoadSaveMenuSub7Sub0(u8 index) {
    closeCalls++;
    closedBox = index;
}

static void seedPicker(void) {
    gameState = (GameState){0};
    gameState.m26C_party[CASTER_ID] = (GameStateCharacter){
        .m4C_HP = 70, .m4E_MaxHP = MAX_HP, .m50_MP = START_MP, .m52_MaxMP = START_MP, .m5B_ether = 6,
    };
    gameState.m26C_party[RECIPIENT_ID] = (GameStateCharacter){ .m4C_HP = 40, .m4E_MaxHP = MAX_HP };
    gameState.m16C0_abilities[CASTER_ID].m0_unlockedAbilitiesBitField[1] = menu2BitmaskMsbFirst[ETHER_ID];

    itemData = (MenuContext_330){ .m20_perCharacter = { [CASTER_ID] = etherTable.base } };
    drawFlags = (MenuContext_33C){ .m30_partyMemberId = { CASTER_ID, 0xFF, RECIPIENT_ID } };
    cursors = (MenuContext_428){0};
    etherMenu = (MenuContext_430){0};
    pointerGlyph = (MenuContext_444){0};
    partyCardsAllocated = 0;
    menu = (MenuContext){
        .m330_itemData = &itemData,
        .m33C_drawFlags = &drawFlags,
        .m428_cardCursors = &cursors,
        .m430_etherMenu = &etherMenu,
        .m444_pointerGlyphs = { &pointerGlyph },
        .m4DC_currentlySelectedCharacter = 0,
    };
}

static void runPicker(const char* name, const u8* buttons, size_t frames,
                      u16 expectedRecipientHP, u16 expectedMP, unsigned expectedSounds) {
    scenario = name;
    inputs = buttons;
    inputCount = frames;
    nextInput = 0;
    soundCalls = 0;
    closeCalls = 0;
    closedBox = 0;
    seedPicker();

    useEtherOnParty(0, ETHER_ID, 0);

    EXPECT(nextInput == inputCount);
    EXPECT(gameState.m26C_party[CASTER_ID].m4C_HP == 70);
    EXPECT(gameState.m26C_party[RECIPIENT_ID].m4C_HP == expectedRecipientHP);
    EXPECT(gameState.m26C_party[CASTER_ID].m50_MP == expectedMP);
    EXPECT(soundCalls == expectedSounds);
    EXPECT(cursors.m140_enabled[0] == 0);
    EXPECT(cursors.m140_enabled[1] == 0);
    EXPECT(cursors.m140_enabled[2] == 0);
    EXPECT(drawFlags.m46_draw1E08 == 0);
    EXPECT(partyCardsAllocated == 0);
    EXPECT(closeCalls == 1);
    EXPECT(closedBox == 2);
}

int main(void) {
    /* The final draw tick in each script is for cleanup. */
    static const u8 confirm[] = { NEXT_TARGET, IDLE, CONFIRM, CANCEL, NO_BUTTON };
    static const u8 cancel[] = { NEXT_TARGET, IDLE, CANCEL, NO_BUTTON };
    runPicker("confirm slot 2", confirm, sizeof(confirm), 64, 7, 1);
    runPicker("cancel from slot 2", cancel, sizeof(cancel), 40, 14, 0);
    printf("menu Ether target: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
