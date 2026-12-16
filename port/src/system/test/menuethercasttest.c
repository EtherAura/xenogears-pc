/* Exercise the native on-foot Ether picker and healing with synthetic state. */
#include <stddef.h>
#include <stdlib.h>
#include "main/dialog.h"
#include "main/game_state.h"
#include "main/memory.h"
#include "menu/menu.h"
#include "pc_retail_heap.h"

enum {
    CASTER_ID = 3, NONPARTY_ID = 4, RECIPIENT_ID = 5, ETHER_ID = 1,
    MAX_HP = 100, NONPARTY_HP = 11, MP_COST = 7,
    CONFIRM = 4, CANCEL = 5, NO_BUTTON = 0xFF,
    ETHER_ENTRY_BASE = 0x370, ETHER_ENTRY_SIZE = 0x28,
};

static struct EtherTable {
    MenuEtherData base[ETHER_ENTRY_BASE / sizeof(MenuEtherData)];
    MenuEtherEntry entries[12];
} etherTable;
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
static unsigned soundCalls;
static u8 soundId;
static size_t soundFrame;
static int checks;
#define CHECK_DETAIL scenario
#include "test/check.h"

void __wrap_menuDraw(void) {
    if (nextInput == inputCount) {
        fprintf(stderr, "%s: unexpected draw after %zu scripted frames\n", scenario, inputCount);
        exit(EXIT_FAILURE);
    }
    menu.m325_menuButton = inputs[nextInput++];
}

void __wrap_playMenuSoundEffect(u8 id) {
    soundCalls++;
    soundId = id;
    soundFrame = nextInput;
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
void __wrap_processLoadSaveMenuSub7Sub0(u8 index) {}

static void seedCast(u16 casterHP, u16 recipientHP, u16 mp) {
    gameState = (GameState){0};
    gameState.m26C_party[CASTER_ID] = (GameStateCharacter){
        .m4C_HP = casterHP, .m4E_MaxHP = MAX_HP, .m50_MP = mp, .m52_MaxMP = MP_COST, .m5B_ether = 6,
    };
    gameState.m26C_party[RECIPIENT_ID] = (GameStateCharacter){ .m4C_HP = recipientHP, .m4E_MaxHP = MAX_HP };
    gameState.m26C_party[NONPARTY_ID].m4C_HP = NONPARTY_HP;
    gameState.m16C0_abilities[CASTER_ID].m0_unlockedAbilitiesBitField[1] = menu2BitmaskMsbFirst[ETHER_ID];

    etherTable = (struct EtherTable){
        .base = { [ETHER_ID] = { .m11_power = 4 } },
        .entries = { [ETHER_ID] = { .m0_flags = 1, .m13_cost = MP_COST } },
    };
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
    };
}

int main(void) {
    static const struct {
        const char* name;
        u16 casterHP, recipientHP, mp;
        u8 buttons[3];
        size_t frames;
        u16 expectedCasterHP, expectedRecipientHP, expectedMP;
        unsigned expectedSoundCalls;
        u8 expectedSoundId;
    } cases[] = {
        /* Each script includes the final draw after leaving the picker loop. */
        { "party heal", 90, 40, 7, { CONFIRM, NO_BUTTON, NO_BUTTON }, 3, 100, 64, 0, 1, 0x37 },
        { "full HP", 100, 100, 7, { CONFIRM, CANCEL, NO_BUTTON }, 3, 100, 100, 7, 1, 4 },
        { "insufficient MP", 90, 40, 6, { CONFIRM, NO_BUTTON }, 2, 90, 40, 6, 0, 0 },
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        scenario = cases[i].name;
        inputs = cases[i].buttons;
        inputCount = cases[i].frames;
        nextInput = 0;
        soundCalls = 0;
        soundId = 0;
        soundFrame = 0;
        seedCast(cases[i].casterHP, cases[i].recipientHP, cases[i].mp);

        useEtherOnParty(0, ETHER_ID, 0);

        CHECK(nextInput == inputCount);
        CHECK(gameState.m26C_party[CASTER_ID].m4C_HP == cases[i].expectedCasterHP);
        CHECK(gameState.m26C_party[RECIPIENT_ID].m4C_HP == cases[i].expectedRecipientHP);
        CHECK(gameState.m26C_party[NONPARTY_ID].m4C_HP == NONPARTY_HP);
        CHECK(gameState.m26C_party[CASTER_ID].m50_MP == cases[i].expectedMP);
        CHECK(soundCalls == cases[i].expectedSoundCalls);
        if (soundCalls != 0) {
            CHECK(soundId == cases[i].expectedSoundId);
            CHECK(soundFrame == 1);
        }
    }

    printf("menu Ether cast: %d checks passed\n", checks);
    return 0;
}
