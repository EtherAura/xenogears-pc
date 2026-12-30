/* Exercise the native Item list, recipient picker, gold display, Skills and Status with synthetic state. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "main/dialog.h"
#include "main/game_state.h"
#include "main/memory.h"
#include "menu/menu.h"
#include "pc_coach.h"
#include "pc_comfort.h"
#include "pc_gameplay.h"
#include "pc_gametext.h"
#include "pc_pad.h"
#include "pc_perfectworks.h"
#include "pc_retail_heap.h"
#include "pc_state.h"

enum {
    ITEM_ID = 1, INVENTORY_SLOT = 1, TARGET_SLOT = 2, TARGET_ID = 5, CONTROL_ID = 3,
    WOUNDED_HP = 40, MAX_HP = 200, CONTROL_HP = 70,
    IDLE = 0, RIGHT = 0, DOWN = 1, LEFT = 2, UP = 3, CONFIRM = 4, CANCEL = 5, NEXT_MEMBER = 9,
    R2 = 9, L2 = 10, /* openItemMenu's page jumps: page += 8 and page -= 8, clamped */
    LIST_ITEMS = 17, FIRST_LIST_ID = 20,
    QUANTITY_CELLS = 3,
    NAME_POSITIONS = 3, NAME_UVS = 19,
    SKILL_ROWS = 13, COMBO_WIDTH = 5, LEARNED_ENTRY_BASE = 7,
};

void initSkillMenu(void);
void freeSkillMenu(void);
u32 computeSkillLearnPercent(u8 slot, u8 index);
void setupSkillEntryProgress(u8 index, u8 state, u16* image, u32 pct);
void setupSkillMenuPage(u8 slot);
void drawSkillMenu(void);
void setupStatusMenuForCharacter3Sub2Sub1(s32 max, s32 x, s32 y, u8 compare, u8 hidden);

GameState gameState;
s32 g_playTimeInVsync;
static MenuContext menu;
MenuContext* gMenuContext = &menu;
static MenuContext_33C drawFlags;
static MenuContext_428 cursors;
static MenuContext_42C itemMenu;
static MenuContext_43C scrollThumb;
static MenuContext_444 pointers[2];
static MenuUsableItem items[ITEM_ID + 1];
static MenuContext_330 itemData = { .m1C_usableItems = items };

/* Synthetic bit tables for the native party and Skills mask helpers. */
u16 menu2Bitmask[] = { 1, 2, 4 };
u16 menu2BitmaskMsbFirst[SKILL_ROWS];
u8 skillComboGlyphs[SKILL_ROWS * COMBO_WIDTH];
u8 g_menuOpenArg, partyCardsAllocated;
s32 partyCardLayoutX[3], partyCardLayoutY[3], gearCardLayoutX[3], gearCardLayoutY[3];
s32 saveGameMainMenuConfig5[8];
u8 listMenuLabelConfig[2][8];
u8 skillPageLabelConfig[2 * 8];
u16 textSpriteMode0, textSpriteMode1;
u16 itemListScrollThumbHeight, itemListScrollStep;
s32 itemListMaxPage;
/* Layout and texture coordinates for the native character-name label. */
s32 characterNameLabelX[NAME_POSITIONS], characterNameLabelY[NAME_POSITIONS];
s32 infocardNameU[NAME_UVS], infocardNameV[NAME_UVS];
/* Scratch and zero layout offsets for the native Status gauges. */
s32 scaledStatsVar0, scaledStatsVar1, scaledStatsVar2, scaledStatsVar3, scaledStatsVar4;
u8 scaledStatsVar5, scaledStatsVar6;
s32 statusStatGaugePositionX, statusStatGaugePositionY;
s32 statusStatValuePositionX, statusStatValuePositionY;
s32 statusEquipNamesY[13];

static const char* scenario;
static const u8* inputs;
static size_t inputCount, nextInput;
static const u8 statusScript[] = { NEXT_MEMBER, CANCEL };
static const u8 skillScript[] = { R2, L2, CANCEL, IDLE }; /* freeSkillMenu draws once after Cancel. */
static struct {
    size_t frame;
    u8 slot;
} skillPages[3];
static size_t skillPageCount, skillUnloadFrame, skillFreeFrame;
static const u8 skillTeardownScript[] = { IDLE };
static struct SkillCalls {
    int arrows;
    u8 which, mode;
    int step, sharedAt, closeAt, drawAt, clearAt, freeAt;
    u8 sharedMode, box, draw438, labelCount;
    u8* labelFlags;
    MenuContext_438* page;
    int pageFrees;
} skillCalls;
static u8 idAfterConfirm, countAfterConfirm;
static const u8 listScript[] = {
    DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN,
    DOWN, DOWN, RIGHT, RIGHT, LEFT, CANCEL,
};
/* Up and Left across the first-page boundary, with an in-page Up as the control. */
static const u8 boundaryScript[] = {
    DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN,
    UP, UP, UP, UP, UP, UP, UP,
    UP, UP, DOWN, UP,
    DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN,
    UP, UP, UP, UP, UP, UP, UP,
    LEFT, LEFT, LEFT, CANCEL,
};
/* R2 and L2 page jumps, each pressed twice so the second clamps at the list's end. */
static const u8 pageJumpScript[] = {
    DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN,
    R2, R2, L2, L2, CANCEL,
};
/* Confirm slot 16 on the second page, scroll to the first page's top row, Confirm again to swap. */
static const u8 swapScript[] = {
    DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN,
    CONFIRM,
    UP, UP, UP, UP, UP, UP, UP,
    UP,
    CONFIRM, CANCEL,
};
static const u8 swapCancelScript[] = {
    CONFIRM, RIGHT, CANCEL, CONFIRM, RIGHT, CONFIRM, CANCEL,
};
static struct {
    u8 ids[sizeof(gameState.m2026_inventory0Ids)];
    u8 counts[sizeof(gameState.m1F90_inventory0Counts)];
} swapCancelInventoryAtDraw[sizeof(swapCancelScript)];
/* m50_draw444[1] (the swap pointer) as each menuDraw finds it: the previous frame's glyph update. */
static u8 swapGlyphAtDraw[sizeof(swapScript)];
/* useItemOnParty's recipient path: its window (index 2) and party cards. */
static int recipientWindowHits, partyCardHits;
static const u8 quantityScript[] = { RIGHT, RIGHT, CANCEL };
static int flipSquare, menuComfort, menuSquare, soundCount, lastSound, thumbUpdates;
static s32 descriptionId;
static struct {
    size_t frame;
    s32 cursor, page, id;
    u8 showSelected;
    u8 nameTag, countTag;
} listSelections[sizeof(boundaryScript) > sizeof(listScript) ? sizeof(boundaryScript) : sizeof(listScript)];
static size_t selectionCount;
static int checks;
#define CHECK_DETAIL scenario
#include "test/check.h"

static int checkStatusSnapshot(const u16 expected[7], u8 targetPower) {
    for (size_t stat = 0; stat < 7; stat++) {
        CHECK(menu.m330_itemData->mB8_computedStats[stat] == expected[stat]);
    }
    CHECK(gameState.m26C_party[TARGET_ID].m4_weaponSlots[0].m0_weaponPower == targetPower);
    return 0;
}

void __wrap_menuDraw(void) {
    if (nextInput == inputCount) {
        fprintf(stderr, "%s: input script exhausted at menuDraw frame %zu\n", scenario, nextInput + 1);
        exit(EXIT_FAILURE);
    }
    if (inputs == skillTeardownScript) {
        skillCalls.drawAt = ++skillCalls.step;
        skillCalls.draw438 = drawFlags.m4D_draw438;
    }
    if (inputs == statusScript && nextInput == 1) {
        /* The first member has been refreshed. The second draw precedes the next refresh. */
        static const u16 expected[] = { 39, 80, 20, 12, 15, 11, 8 };
        scenario = "Status at second draw (before refreshing ID 5)";
        if (checkStatusSnapshot(expected, 55)) {
            exit(EXIT_FAILURE);
        }
    }
    if (nextInput > 0 && inputs[nextInput - 1] == CONFIRM) {
        /* Observe depletion before setupItemMenuPage can normalize the slot. */
        idAfterConfirm = gameState.m2026_inventory0Ids[INVENTORY_SLOT];
        countAfterConfirm = gameState.m1F90_inventory0Counts[INVENTORY_SLOT];
    }
    if (inputs == swapScript) {
        swapGlyphAtDraw[nextInput] = drawFlags.m50_draw444[1];
    }
    if (inputs == swapCancelScript) {
        memcpy(swapCancelInventoryAtDraw[nextInput].ids, gameState.m2026_inventory0Ids,
               sizeof(gameState.m2026_inventory0Ids));
        memcpy(swapCancelInventoryAtDraw[nextInput].counts, gameState.m1F90_inventory0Counts,
               sizeof(gameState.m1F90_inventory0Counts));
    }
    menu.m325_menuButton = inputs[nextInput++];
    if (flipSquare && nextInput == 1) menuSquare = menuSquare == 6 ? 7 : 6;
}

/* Observe only allocations made by the native menu-box initializer. */
static struct BoxAllocations {
    int count;
    MenuContext_364* box;
    MenuContext_380* anim;
} *boxAllocations;

static struct BoxReleases {
    u8 index, enabledAtFree, animatingAtFree;
    int count;
    void* freed[2];
} *boxReleases;

struct EquipCall {
    enum { EQUIP_RENDER, EQUIP_UPLOAD, EQUIP_SYNC, EQUIP_FREE } kind;
    void* image;
    u8* name;
    u8 id;
    s32 half, syncMode;
    RECT rect;
};
static struct EquipCalls {
    void* image;
    int allocations;
    size_t count;
    struct EquipCall calls[5 + 4 * 2 + 1]; /* Five renders, four upload/sync pairs and one free. */
} *equipCalls;

static void recordEquipCall(struct EquipCall call) {
    size_t i = equipCalls->count++;
    if (i < sizeof(equipCalls->calls) / sizeof(equipCalls->calls[0])) {
        equipCalls->calls[i] = call;
    }
}

/* Host storage for the picker's temporary presentation buffers. */
void* allocateHeap(s32 size, s32 flags) {
    void* storage = calloc(1, (size_t)size);
    if (storage == NULL) {
        fprintf(stderr, "%s: could not allocate %d bytes for menu presentation\n", scenario, size);
        exit(EXIT_FAILURE);
    }
    if (inputs == skillTeardownScript && size == sizeof(MenuContext_438)) {
        skillCalls.page = storage;
    }
    if (boxAllocations) {
        boxAllocations->count++;
        if (size == sizeof(MenuContext_364)) boxAllocations->box = storage;
        if (size == sizeof(MenuContext_380)) boxAllocations->anim = storage;
    }
    if (equipCalls) {
        equipCalls->allocations++;
        equipCalls->image = storage;
    }
    return storage;
}

s32 freeHeap(void* storage) {
    if (equipCalls) {
        recordEquipCall((struct EquipCall){ .kind = EQUIP_FREE, .image = storage });
        return 0; /* Keep the allocation alive for pointer comparisons and duplicate frees. */
    }
    if (boxReleases) {
        struct BoxReleases* r = boxReleases;
        if (r->count == 0) {
            const MenuContext_33C* flags = gMenuContext->m33C_drawFlags;
            r->enabledAtFree = flags->m20_menuBoxEnabled[r->index];
            r->animatingAtFree = flags->m27_menuBoxAnimating[r->index];
        }
        if (r->count < 2) r->freed[r->count] = storage;
        r->count++;
        return 0; /* The box fixture owns both objects on the stack. */
    }
    if (inputs == skillTeardownScript && storage == skillCalls.page) {
        skillCalls.freeAt = ++skillCalls.step;
        skillCalls.pageFrees++;
        return 0; /* Keep the page alive to count duplicate frees safely. */
    }
    if (inputs == skillScript && storage == menu.m438_skillMenu) {
        skillFreeFrame = nextInput;
    }
    free(storage);
    return 0;
}

s32 pcHeapRequest(s32 nativeSize, s32 retailSize) { return nativeSize; }
s32 pcHeapRequestBytes(s32 size) { return size; }
s32 pcHeapRequestType(const char* name, s32 size) { return size; }
void* pcAllocTextImage(s32 size) { return allocateHeap(size, 0); }

/* Presentation and audio endpoints. */
static u8 emptyText[2];
static u8 taggedItemName[2];
static u8 weaponName[2], accessoryName[2], gearWeaponName[2], gearAccessoryName[2];
static u8 skillPercentCodes[3][2];
static const u8 glyphPolyCounts[] = { 2, 1, 1, 1, 1 };
static struct GlyphCall {
    void* font;
    s32 glyph;
    void* polys;
    s32 oddOrEven;
    s16 x, y;
    u16 scale;
} glyphCalls[sizeof(glyphPolyCounts)];
static size_t glyphCallCount;
static int captureGlyphs;
static int coach, drawingSkills;
static struct SkillDraw {
    unsigned names, values, bars, learned;
    int builds, count[SKILL_ROWS];
    POLY_FT4* glyphs[SKILL_ROWS][8];
} skillDraw;
static struct NameLabelCalls {
    int initCount, tpageCount, setupCount;
    POLY_FT4* initialized;
    POLY_FT4* setup;
    s32 type, blend, x, y;
    u16 tpage;
    u16 setupX, setupY, w, h;
    u8 u, v;
} nameLabelCalls;

u8* getUsableItemName(s32 id) {
    static u8 names[256][2];
    if (menuComfort) {
        names[id][0] = 255 - id; /* Synthetic names in reverse item order. */
        return names[id];
    }
    if (inputs == quantityScript) {
        taggedItemName[0] = id;
        return taggedItemName;
    }
    return emptyText;
}
static int learningRate = 100;
static int promptSwap;
static s16 hiddenRenderWidth;
static RECT hiddenUploadRect;
static int hiddenUploads;
static RECT itemHintUploadRect;
static int itemHintUploads;
static int hintPicture;

s32 pcGameTextCompare(const u8* a, const u8* b) { return a[0] - b[0]; }
int pcGameplayMenuComfort(void) { return menuComfort; }
int pcGameplayDeathblowLearning(void) { return learningRate; }
int pcGameplayDeathblowCoach(void) { return coach && learningRate != 0; }
/* This member earns three points at 100%, scaled by learningRate. The carry is
 * exercised against real attacks by gameplay_coachtest. */
int pcGameplayDeathblowUses(unsigned loadout, unsigned combo, unsigned progress, unsigned step, unsigned need) {
    if (loadout != 4 || combo >= 7 || step != 3) abort();
    if (!learningRate) return -1;
    if (need <= progress) return 0;
    unsigned gain = step * (unsigned)learningRate;
    return (int)(((need - progress) * 100 - 1) / gain + 1);
}
int pcPadMenuSquare(void) { return menuSquare; }
int pcPadPromptSlot(int slot) { return promptSwap ? slot ^ 1 : slot; }
u8* getDeathblowName(s32 bank, s32 idx) { return emptyText; }
u8* getWeaponName(s32 id) { weaponName[0] = id; return weaponName; }
u8* getAccessoryName(s32 id) { accessoryName[0] = id; return accessoryName; }
u8* getGearWeaponName(s32 id) { gearWeaponName[0] = id; return gearWeaponName; }
u8* getGearAccessoryName(s32 id) { gearAccessoryName[0] = id; return gearAccessoryName; }
s32 setupStringInPolyFT4(struct Font* font, s32 glyph, void* polys, s32 oddOrEven, s16 x, s16 y, u16 scale) {
    if (polys) ((POLY_FT4*)polys)[oddOrEven].u0 = (u8)glyph;
    if (drawingSkills) {
        POLY_FT4* p = (POLY_FT4*)polys + oddOrEven;
        if (oddOrEven != menu.m308_oddOrEven || font != menu.m2DC_font || scale != 0x1000) abort();
        p->x0 = x;
        p->y0 = y;
        p->u0 = glyph; /* Tag the quad so the draw can identify cached glyphs too. */
        skillDraw.builds++;
    }
    if (captureGlyphs) {
        size_t i = glyphCallCount++;
        if (i < sizeof(glyphPolyCounts)) {
            glyphCalls[i] = (struct GlyphCall){ font, glyph, polys, oddOrEven, x, y, scale };
            return glyphPolyCounts[i];
        }
    }
    return 1; /* One rendered quad per glyph submitted by the native code. */
}

/* Observe drawSkillMenu at the ordering table, including the game's own
 * names, values, learned glyphs and bars. */
s32 RotTransPers4(SVECTOR* a, SVECTOR* b, SVECTOR* c, SVECTOR* d, s32* x0, s32* x1, s32* x2, s32* x3,
                  s32* depth, s32* flag) { return 0; }
void pcTextureClassDefault(void* prim, int kind) {}
void pcTextureTextPrim(void* ot, void* prim) {
    MenuContext_438* page = menu.m438_skillMenu;
    for (int i = 0; i < SKILL_ROWS; i++) {
        int buffer = page->m0_names[i].m7D_oddOrEven;
        if (prim == &page->m0_names[i].m0_polys[buffer]) skillDraw.names |= 1u << i;
        if (prim == &page->m680_values[i].m0_polys[buffer]) skillDraw.values |= 1u << i;
    }
}
static int hintQuads = -1; /* counted while the hint for Square is drawn */
void pcTextureHudPrim(void* ot, void* prim) {
    if (hintQuads >= 0) {
        if (hintQuads == 0) hintPicture = ((POLY_FT4*)prim)->u0;
        hintQuads++;
        return;
    }
    MenuContext_438* page = menu.m438_skillMenu;
    if (prim == &page->mD00_characterName.m0_polys[page->mD00_characterName.m7D_oddOrEven]) return;
    for (int i = 0; i < SKILL_ROWS; i++) {
        if (prim == &page->m21D0_bars[i][page->m25B0_barOddOrEven[i]]) {
            skillDraw.bars |= 1u << i;
            return;
        }
        if (prim == &page->mD80_glyphs[i][0][page->m2589_glyphOddOrEven[i]]) {
            skillDraw.learned |= 1u << i;
            return;
        }
    }
    POLY_FT4* p = prim;
    int row = (p->y0 - 0x1F) / 13;
    if (row < 0 || row >= SKILL_ROWS || skillDraw.count[row] >= 8) abort();
    skillDraw.glyphs[row][skillDraw.count[row]++] = p;
}

u8* getDialogParamPointer(u8* data, s32 id) {
    descriptionId = id;
    return emptyText;
}
u8* pcGameTextItemDescription(u8* data, s32 id, s32 member) {
    if (member != 15) abort();
    return getDialogParamPointer(data, id);
}
void decodeCharacterCodes(u16* codes, u8* out, u32 count) {
    out[0] = 0;
    if (count == 3) {
        memcpy(skillPercentCodes, codes, sizeof(skillPercentCodes));
    }
    if (inputs == quantityScript && count == 2) {
        const u8* bytes = (const u8*)codes;
        int tens = bytes[0] == 0xC3 ? 0 : bytes[0] - 0x10;
        int ones = bytes[2] - 0x10;
        if (bytes[1] == 0 && bytes[3] == 0 && tens >= 0 && tens <= 9 && ones >= 0 && ones <= 9) {
            out[0] = 10 * tens + ones;
        }
    }
}
s32 renderString(u8* text, u16* image, s16 width, s32 odd) {
    if (equipCalls) {
        recordEquipCall((struct EquipCall){ .kind = EQUIP_RENDER, .image = image, .name = text,
                                           .id = text[0], .half = odd });
        return text[0];
    }
#if VERSION_JP
    if (!strcmp((const char*)text, "\x52\x52\x52\x52\x52\x52")) { hiddenRenderWidth = width; return 48; } /* a deathblow's name still hidden */
#else
    if (!strcmp((const char*)text, "\x60\x60\x60\x60\x60\x60")) { hiddenRenderWidth = width; return 48; }
#endif
    /* Carry the submitted item ID and decoded quantity in the label widths. */
    if (inputs == quantityScript && (text == taggedItemName || odd == 1)) {
        return text[0];
    }
    return 0;
}
void LoadImage(RECT* rect, void* data) {
    if (equipCalls) recordEquipCall((struct EquipCall){ .kind = EQUIP_UPLOAD, .image = data, .rect = *rect });
    if (hiddenRenderWidth >= 0 && rect->x >= 0x180 && rect->y >= 0x80) {
        hiddenUploadRect = *rect;
        hiddenUploads++;
    }
    if (rect->x == 0x140 && rect->y >= 0x4E && rect->y < 0x80) {
        itemHintUploadRect = *rect;
        itemHintUploads++;
    }
}
s32 DrawSync(s32 mode) {
    if (equipCalls) recordEquipCall((struct EquipCall){ .kind = EQUIP_SYNC, .syncMode = mode });
    return 0;
}
void SetSemiTrans(void* poly, s32 enabled) {}
void SetShadeTex(void* poly, s32 enabled) {}
void SetPolyFT4(void* poly) {}
void SetDrawMode(DR_MODE* mode, s32 dfe, s32 dtd, s32 tpage, RECT* tw) {}
u16 GetClut(s32 x, s32 y) { return 0; }
void initMenuTiles1Sub(POLY_FT4* poly) {}
s32 initMenuTiles6Sub(struct Font* font, s32 glyph, POLY_FT4 (*polys)[2], s32 oddOrEven, s16 x, s16 y,
                      u16 scale, u8 flipX, u8 flipY) {
    return 1;
}
void SetPolyG4(void* poly) {
    if (inputs == skillTeardownScript) {
        /* Require explicit black vertices even though the page was zeroed. */
        memset(poly, 0xA5, sizeof(POLY_G4));
    }
}
u16 GetTPage(s32 type, s32 blend, s32 x, s32 y) {
    nameLabelCalls.tpageCount++;
    nameLabelCalls.type = type;
    nameLabelCalls.blend = blend;
    nameLabelCalls.x = x;
    nameLabelCalls.y = y;
    return nameLabelCalls.tpage;
}
void initMemoryCardTransparentPoly(POLY_FT4* poly) {
    nameLabelCalls.initCount++;
    nameLabelCalls.initialized = poly;
}
void setupMenuPolyFT4(POLY_FT4* poly, u16 x, u16 y, u8 u, u8 v, u16 w, u16 h) {
    nameLabelCalls.setupCount++;
    nameLabelCalls.setup = poly;
    nameLabelCalls.setupX = x;
    nameLabelCalls.setupY = y;
    nameLabelCalls.u = u;
    nameLabelCalls.v = v;
    nameLabelCalls.w = w;
    nameLabelCalls.h = h;
}
void countField33C_C(u8 count, u8* flags) {
    if (inputs == skillTeardownScript) {
        skillCalls.clearAt = ++skillCalls.step;
        skillCalls.labelCount = count;
        skillCalls.labelFlags = flags;
    }
}
void j_setupMenuContext4E0(u8 count, MenuContext_4E0* labels, void* config, u8* flags) {}
void updateMenuSelection2(s32 count, MenuContext_4E0* rows, void* unused, s32* xOffsets,
                          u8* flags, u8 sel, u8 base, u8 mode) {}
void setMenuPolyShadeMode(POLY_FT4* poly, u8 mode) {}
void setMenuBoxShadeMode(u8 box, u8 mode) {}
void __wrap_setupPartyCard(MenuContext_1E08* card, u8 id, u8 row, s32* x, s32* y, u8 mode) { partyCardHits++; }
void __real_iniMenuContext364And380(u8 index, u16 x, u16 y, u16 width, u16 height,
                                   u8 animate, u8 transformDisabled, s32 otIndex, u8 drawInner);
void __wrap_iniMenuContext364And380(u8 index, u16 x, u16 y, u16 width, u16 height,
                                   u8 animate, u8 transformDisabled, s32 arg7, u8 arg8) {
    recipientWindowHits += index == 2;
}
void __real_processLoadSaveMenuSub7Sub0(u8 index);
void __wrap_processLoadSaveMenuSub7Sub0(u8 index) {
    if (inputs == skillTeardownScript) {
        skillCalls.closeAt = ++skillCalls.step;
        skillCalls.box = index;
    }
}
void __wrap_processLoadSaveMenuSub1(void) {}
void processLoadSaveMenuSub2(u8 show, u8 hideGold) {}
void setupScrollBarThumb(s32 x, s32 y, s32 height) { thumbUpdates++; }
void disableDraw428(void) {}
void playSoundEffect(s32 id) {
    soundCount++;
    lastSound = id;
}

static void observeItemPage(void) {
    static SeqFile sequence; /* Zero sequence id leaves the sound number intact. */
    menu.m2E4_musicSequence = &sequence;
    menu.m32A_soundEnabled = 1;
    soundCount = lastSound = thumbUpdates = 0;
}

/* Status presentation. The native loop, party cycling and stat refresh run as linked. */
void initStatusMenu(void) {}
void initStatusMenuSub0(u8 show) {}
void initStatusMenuSub1(u8 which, u8 mode) {
    if (inputs == skillTeardownScript) {
        skillCalls.arrows++;
        skillCalls.which = which;
        skillCalls.mode = mode;
    }
}
void setupStatusMenuForCharacter3(u8 slot, u8 mode) {}
void setupStatusMenuForCharacter4(void) {}
void processLoadSaveMenuSub3(u8 row) {}
void processLoadSaveMenuSub8(u8 row) {}
void updateCursorPolysLocation(s32 idx, u8 draw) {}
void resetCursorState(void) {}
void hideSubMenuLabels(void) {}
void __wrap_setupStatusMenuForCharacter3Sub2(u8 slot, u8 alt, u8 compare, u8 hidden) {}
void __real_setupStatusScreenEquipNames(u8 slot, u8 mode, u8 compare, u8 isGear);
void __wrap_setupStatusScreenEquipNames(u8 slot, u8 mode, u8 compare, u8 isGear) {}

/* Child menus are outside the input script. */
void pcMenuChild(s32 sub) { abort(); }
void runEquipMenu(u8 slot, u8 arg1, u8 mode) { abort(); }
void freeEquipMenu(void) { abort(); }
void __wrap_runEtherListMenu(u8 slot, u8 flag, u8 mode) { abort(); }
void __wrap_freeEtherListMenu(u8 mode) { abort(); }
u8 __wrap_runSkillMenu(u8 slot) { abort(); }
int pcGameplayOriginalBugFixes(void) { abort(); }

/* The loop tests start with no learned skills, so only the requirements table is read. */
void __wrap_loadSharedMenuData2(u8 mode) {
    static MenuStatTable requirements[11];
    if (inputs == skillTeardownScript) {
        skillCalls.sharedAt = ++skillCalls.step;
        skillCalls.sharedMode = mode;
    } else if (inputs != skillScript) {
        abort();
    }
    if (mode == 4) {
        menu.m438_skillMenu->m2578_skillRequirements = requirements;
    } else if (mode == 0x14) {
        if (inputs == skillScript) skillUnloadFrame = nextInput;
    } else {
        abort();
    }
}

/* setupSkillMenuPage shares an object with the loop and passes its slot here once per refresh. */
void __real_setupCharacterNameLabel(MenuContext_4E0* label, u8 slot, u8 isGear, u8 pos);
void __wrap_setupCharacterNameLabel(MenuContext_4E0* label, u8 slot, u8 isGear, u8 pos) {
    if (inputs == skillScript) {
        if (skillPageCount == sizeof(skillPages) / sizeof(skillPages[0])) {
            fprintf(stderr, "%s: unexpected Skills refresh at frame %zu\n", scenario, nextInput);
            exit(EXIT_FAILURE);
        }
        skillPages[skillPageCount].frame = nextInput;
        skillPages[skillPageCount++].slot = slot;
    }
    __real_setupCharacterNameLabel(label, slot, isGear, pos);
}

/* runItemList supplies the storage normally loaded by initItemMenu. */
void __wrap_initItemMenu(void) {}

void __real_setupItemMenuSelection(s32 cursor, s32 page);
void __wrap_setupItemMenuSelection(s32 cursor, s32 page) {
    if (selectionCount == sizeof(listSelections) / sizeof(listSelections[0])) {
        fprintf(stderr, "%s: unexpected selection at frame %zu\n", scenario, nextInput);
        exit(EXIT_FAILURE);
    }
    descriptionId = -1;
    __real_setupItemMenuSelection(cursor, page);
    listSelections[selectionCount].frame = nextInput;
    listSelections[selectionCount].cursor = cursor;
    listSelections[selectionCount].page = page;
    listSelections[selectionCount].id = descriptionId;
    listSelections[selectionCount].showSelected = menu.m42C_itemMenu->m1194_showSelected;
    listSelections[selectionCount].nameTag = menu.m42C_itemMenu->m1000_selectedName.m7E_stringWidth;
    listSelections[selectionCount].countTag = menu.m42C_itemMenu->m1080_selectedCount.m7E_stringWidth;
    selectionCount++;
}

/* The fixture enters a fresh picker with no save or resume in progress. */
s32 pcResumeMenu(void) { return 0; }
void pcMenuKeep(s32 sub, s32 count, ...) {}
s32 pcMenuSafeId(s32 sub) { return sub; }
void pcSafePoint(s32 where) {}
void pcMenuTake(s32 sub, s32 count, ...) { abort(); }
void pcResumeDone(void) { abort(); }

/* The synthetic HP item has no stat-drive effect. */
static int drivesEnabled;
int pcPerfectWorks(int feature) {
    if (feature != PW_DRIVES) abort();
    return drivesEnabled;
}
/* Cheats (F1 > Battles > Cheats): Items not used up, for the scenario that turns it on. */
static int keepItems;
int pcGameplayCheat(int cheat) { return cheat == PC_CHEAT_KEEP_ITEMS && keepItems; }

static void setupPicker(const char* name, const u8* script, size_t frames, u16 startHP) {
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
}

static int runPicker(const char* name, const u8* script, size_t frames, u16 startHP,
                     u16 expectedHP, u8 expectedMask, u8 expectedId, u8 expectedCount) {
    setupPicker(name, script, frames, startHP);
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

static int runPartyHeal(const char* name, u16 firstHP, u16 expectedFirstHP) {
    enum { NONPARTY_ID = 4, NONPARTY_HP = 11 };
    static const u8 confirm[] = { IDLE, CONFIRM, IDLE, IDLE };

    setupPicker(name, confirm, sizeof(confirm), WOUNDED_HP);
    items[ITEM_ID].m4_target = 1;
    gameState.m26C_party[CONTROL_ID].m4C_HP = firstHP;
    gameState.m26C_party[NONPARTY_ID] = (GameStateCharacter){ .m4C_HP = NONPARTY_HP, .m4E_MaxHP = MAX_HP };

    u8 mask = useItemOnParty(0, INVENTORY_SLOT);
    CHECK(nextInput == inputCount);
    CHECK(mask == 5);
    CHECK(gameState.m26C_party[CONTROL_ID].m4C_HP == expectedFirstHP);
    CHECK(gameState.m26C_party[TARGET_ID].m4C_HP == 90);
    CHECK(gameState.m26C_party[NONPARTY_ID].m4C_HP == NONPARTY_HP);
    CHECK(idAfterConfirm == 0);
    CHECK(countAfterConfirm == 0);
    CHECK(gameState.m2026_inventory0Ids[INVENTORY_SLOT] == 0);
    CHECK(gameState.m1F90_inventory0Counts[INVENTORY_SLOT] == 0);

    items[ITEM_ID].m4_target = 0;
    memset(&gameState.m26C_party[NONPARTY_ID], 0, sizeof(gameState.m26C_party[NONPARTY_ID]));
    return 0;
}

typedef struct {
    u8 index, animate, drawInner, buffer;
    RECT rect;
    u8 transformDisabled;
    s32 otIndex;
} MenuBoxCase;

static int checkMenuBoxInit(const MenuBoxCase* c, struct BoxAllocations* allocated) {
    enum { SLOTS = sizeof(drawFlags.m20_menuBoxEnabled) };
    MenuContext_364 boxes[SLOTS], untouchedBox;
    MenuContext_380 anims[SLOTS], untouchedAnim;
    MenuContext_33C flags = { 0 };
    MenuContext context = { .m308_oddOrEven = c->buffer, .m33C_drawFlags = &flags };
    MenuContext* savedMenu = gMenuContext;
    struct BoxAllocations* savedAllocations = boxAllocations;
    struct NameLabelCalls savedCalls = nameLabelCalls;
    u8 index = c->index;

    /* Stale progress and nonzero vertex Z must be overwritten on reuse. */
    memset(&untouchedBox, 0xA5, sizeof(untouchedBox));
    memset(&untouchedAnim, 0x5A, sizeof(untouchedAnim));
    for (int i = 0; i < SLOTS; i++) {
        memcpy(&boxes[i], &untouchedBox, sizeof(untouchedBox));
        memcpy(&anims[i], &untouchedAnim, sizeof(untouchedAnim));
        context.m364_menuBoxes[i] = &boxes[i];
        context.m380_menuBoxAnims[i] = &anims[i];
        flags.m20_menuBoxEnabled[i] = 0x10 + i;
        flags.m27_menuBoxAnimating[i] = 0x20 + i;
    }
    flags.m20_menuBoxEnabled[index] = 0;
    flags.m27_menuBoxAnimating[index] = 0;

    gMenuContext = &context;
    boxAllocations = allocated;
    __real_iniMenuContext364And380(index, c->rect.x, c->rect.y, c->rect.w, c->rect.h,
                                  c->animate, c->transformDisabled, c->otIndex, c->drawInner);
    boxAllocations = savedAllocations;
    gMenuContext = savedMenu;
    nameLabelCalls = savedCalls; /* setupMenuContext364 calls GetTPage. */

    for (int i = 0; i < SLOTS; i++) {
        if (i == index) continue;
        CHECK(context.m364_menuBoxes[i] == &boxes[i]);
        CHECK(context.m380_menuBoxAnims[i] == &anims[i]);
        CHECK(flags.m20_menuBoxEnabled[i] == 0x10 + i);
        CHECK(flags.m27_menuBoxAnimating[i] == 0x20 + i);
        CHECK(memcmp(&boxes[i], &untouchedBox, sizeof(untouchedBox)) == 0);
        CHECK(memcmp(&anims[i], &untouchedAnim, sizeof(untouchedAnim)) == 0);
    }

    const MenuContext_364* box = context.m364_menuBoxes[index];
    const MenuContext_380* anim = context.m380_menuBoxAnims[index];
    if (index == 2) {
        CHECK(allocated->count == 2);
        CHECK(box != NULL && box == allocated->box);
        CHECK(anim != NULL && anim == allocated->anim);
    } else {
        CHECK(allocated->count == 0);
        CHECK(box == &boxes[index]);
        CHECK(anim == &anims[index]);
    }

    if (c->animate) {
        CHECK(anim->m10_boxIndex == index);
        CHECK(anim->m0_x == c->rect.x && anim->m2_y == c->rect.y);
        CHECK(anim->m4_width == c->rect.w && anim->m6_height == c->rect.h);
        CHECK(anim->m12_transformDisabled == c->transformDisabled);
        CHECK(anim->mC_otIndex == c->otIndex);
        CHECK(anim->m8_currentWidth == 0 && anim->mA_currentHeight == 0);
        CHECK(anim->m11_done == 0);
        CHECK(flags.m27_menuBoxAnimating[index] == 1);
        CHECK(flags.m20_menuBoxEnabled[index] == 0);
        if (index < 2) {
            CHECK(memcmp(box, &untouchedBox, sizeof(untouchedBox)) == 0);
        }
    } else {
        const SVECTOR* v = box->m690_backgroundVerts;
        int left = c->rect.x - 160, top = c->rect.y - 112;
        int right = left + c->rect.w, bottom = top + c->rect.h;
        CHECK(flags.m20_menuBoxEnabled[index] == 1);
        CHECK(flags.m27_menuBoxAnimating[index] == 0);
        CHECK(v[0].vx == left && v[0].vy == top && v[0].vz == 0);
        CHECK(v[1].vx == right && v[1].vy == top && v[1].vz == 0);
        CHECK(v[2].vx == left && v[2].vy == bottom && v[2].vz == 0);
        CHECK(v[3].vx == right && v[3].vy == bottom && v[3].vz == 0);
        CHECK(box->m71D_drawInner == c->drawInner);
        CHECK(box->m714_transformDisabled == c->transformDisabled);
        CHECK(box->m718_otIndex == c->otIndex);
        CHECK(box->m71C_oddOrEven == c->buffer);
    }
    return 0;
}

static int runMenuBoxInit(void) {
    static const MenuBoxCase cases[] = {
        /* index, animate, inner, buffer, rectangle, transform disabled, OT index */
        { 0, 1, 1, 0, { 31, 47, 137, 69 }, 3, 0x12345 },
        { 1, 1, 0, 1, { 19, 53, 263, 81 }, 5, 13 },
        { 2, 1, 1, 0, { 43, 27, 149, 95 }, 7, 11 },
        { 0, 0, 0, 0, { 23, 41, 175, 83 }, 1, 17 },
        { 0, 0, 1, 1, { 63, 29, 147, 97 }, 0, 19 },
        { 1, 0, 0, 1, { 37, 59, 121, 73 }, 5, 0x23456 },
        { 1, 0, 1, 0, { 51, 33, 181, 67 }, 3, 23 },
        { 2, 0, 1, 1, { 17, 39, 201, 89 }, 0, 7 },
    };
    const char* savedScenario = scenario;
    char detail[80];
    int failed = 0;

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const MenuBoxCase* c = &cases[i];
        struct BoxAllocations allocated = { 0 };
        snprintf(detail, sizeof(detail), "Menu box %d, %s, inner %d, buffer %d",
                 c->index, c->animate ? "animated" : "immediate", c->drawInner, c->buffer);
        scenario = detail;
        failed |= checkMenuBoxInit(c, &allocated);
        free(allocated.box);
        free(allocated.anim);
    }
    scenario = savedScenario;
    return failed;
}

typedef struct {
    MenuContext_364 box;
    MenuContext_380 anim;
} MenuBoxSlot;

static int checkIdleMenuBox(const MenuContext* context, u8 index, const MenuBoxSlot* slot,
                            const MenuBoxSlot* untouched) {
    CHECK(context->m364_menuBoxes[index] == &slot->box);
    CHECK(context->m380_menuBoxAnims[index] == &slot->anim);
    CHECK(context->m33C_drawFlags->m20_menuBoxEnabled[index] == 1);
    CHECK(context->m33C_drawFlags->m27_menuBoxAnimating[index] == 0);
    CHECK(memcmp(slot, untouched, sizeof(*slot)) == 0);
    return 0;
}

static int checkMenuBoxOpening(u16 width, u16 height, const RECT frames[3]) {
    enum { BOX = 2, NEIGHBOR = 3 };
    MenuBoxSlot active = { .anim = { .m0_x = 40, .m2_y = 50, .m4_width = width, .m6_height = height,
                                     .m10_boxIndex = BOX } };
    MenuBoxSlot neighbor, untouched, finished;
    MenuContext_33C flags = { 0 }, finishedFlags;
    MenuContext context = {
        .m33C_drawFlags = &flags,
        .m364_menuBoxes = { [BOX] = &active.box, [NEIGHBOR] = &neighbor.box },
        .m380_menuBoxAnims = { [BOX] = &active.anim, [NEIGHBOR] = &neighbor.anim },
    };
    struct BoxReleases releases = { .index = BOX };
    struct BoxReleases* savedReleases = boxReleases;
    char detail[80];

    flags.m27_menuBoxAnimating[BOX] = 1;
    flags.m20_menuBoxEnabled[NEIGHBOR] = 1;
    memset(&neighbor, 0x5A, sizeof(neighbor));
    neighbor.anim.m10_boxIndex = NEIGHBOR;
    neighbor.anim.m11_done = 0; /* Only the animating flag keeps this slot idle. */
    memcpy(&untouched, &neighbor, sizeof(untouched));

    gMenuContext = &context;
    scenario = detail;
    for (int tick = 0; tick < 3; tick++) {
        const RECT* r = &frames[tick];
        const SVECTOR* v = active.box.m690_backgroundVerts;
        int left = r->x - 160, top = r->y - 112;
        int right = left + r->w, bottom = top + r->h;
        snprintf(detail, sizeof(detail), "Menu box %dx%d, opening tick %d", width, height, tick + 1);
        context.m308_oddOrEven ^= 1;
        memset(active.box.m690_backgroundVerts, 0xA5, sizeof(active.box.m690_backgroundVerts));
        drawMenu_380();
        CHECK(active.anim.m8_currentWidth == r->w);
        CHECK(active.anim.mA_currentHeight == r->h);
        CHECK(active.anim.m11_done == (tick == 2));
        CHECK(v[0].vx == left && v[0].vy == top && v[0].vz == 0);
        CHECK(v[1].vx == right && v[1].vy == top && v[1].vz == 0);
        CHECK(v[2].vx == left && v[2].vy == bottom && v[2].vz == 0);
        CHECK(v[3].vx == right && v[3].vy == bottom && v[3].vz == 0);
        CHECK(flags.m20_menuBoxEnabled[BOX] == 1);
        CHECK(flags.m27_menuBoxAnimating[BOX] == 1);
        CHECK(active.box.m71C_oddOrEven == context.m308_oddOrEven);
        if (checkIdleMenuBox(&context, NEIGHBOR, &neighbor, &untouched)) return 1;
    }

    snprintf(detail, sizeof(detail), "Menu box %dx%d, tick after completion", width, height);
    memcpy(&finished, &active, sizeof(finished));
    memcpy(&finishedFlags, &flags, sizeof(finishedFlags));
    context.m308_oddOrEven ^= 1;
    drawMenu_380();
    CHECK(memcmp(&active, &finished, sizeof(active)) == 0);
    CHECK(memcmp(&flags, &finishedFlags, sizeof(flags)) == 0);
    if (checkIdleMenuBox(&context, NEIGHBOR, &neighbor, &untouched)) return 1;

    snprintf(detail, sizeof(detail), "Menu box %dx%d, release", width, height);
    boxReleases = &releases;
    __real_processLoadSaveMenuSub7Sub0(BOX);
    boxReleases = savedReleases;
    CHECK(releases.count == 2);
    CHECK(releases.enabledAtFree == 0);
    CHECK(releases.animatingAtFree == 0);
    CHECK(releases.freed[0] == &active.box || releases.freed[1] == &active.box);
    CHECK(releases.freed[0] == &active.anim || releases.freed[1] == &active.anim);
    CHECK(flags.m20_menuBoxEnabled[BOX] == 0);
    CHECK(flags.m27_menuBoxAnimating[BOX] == 0);
    return checkIdleMenuBox(&context, NEIGHBOR, &neighbor, &untouched);
}

static int runMenuBoxOpening(void) {
    /* Each target and current dimension is halved separately when centering. */
    static const RECT wide[] = { { 72, 56, 32, 32 }, { 56, 50, 64, 45 }, { 40, 50, 96, 45 } };
    static const RECT tall[] = { { 46, 82, 32, 32 }, { 40, 66, 45, 64 }, { 40, 50, 45, 96 } };
    MenuContext* savedMenu = gMenuContext;
    const char* savedScenario = scenario;
    const u8* savedInputs = inputs;
    struct NameLabelCalls savedCalls = nameLabelCalls;
    int failed;

    inputs = NULL;
    failed = checkMenuBoxOpening(96, 45, wide);
    failed |= checkMenuBoxOpening(45, 96, tall);
    gMenuContext = savedMenu;
    scenario = savedScenario;
    inputs = savedInputs;
    nameLabelCalls = savedCalls;
    return failed;
}

static int runNameLabelPalettes(void) {
    enum { SLOT = 1, MODE0 = 0x234, MODE1 = 0x345 };
    static const struct {
        u8 isGear, member, gear;
        u16 clut;
    } cases[] = {
        { 0, 4, 2, MODE0 }, { 0, 5, 2, MODE1 },
        { 1, 4, 2, MODE1 }, { 1, 4, 3, MODE0 },
        { 1, 5, 3, MODE0 }, { 1, 5, 2, MODE1 },
        { 0, 5, 3, MODE1 }, { 0, 4, 3, MODE0 },
    };
    MenuContext_4E0 label = { .m7D_oddOrEven = 0xFF };
    u16 savedMode0 = textSpriteMode0, savedMode1 = textSpriteMode1;
    char detail[80];

    memset(label.m0_polys, 0xA5, sizeof(label.m0_polys));
    drawFlags = (MenuContext_33C){ 0 };
    menu = (MenuContext){ .m33C_drawFlags = &drawFlags };
    textSpriteMode0 = MODE0;
    textSpriteMode1 = MODE1;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        u8 buffer = i & 1;
        POLY_FT4* active = &label.m0_polys[buffer];
        const POLY_FT4* inactive = &label.m0_polys[1 - buffer];
        POLY_FT4 before;
        snprintf(detail, sizeof(detail), "%s name, ID %d, gear %d, buffer %d",
                 cases[i].isGear ? "Gear" : "Character", cases[i].member, cases[i].gear, buffer);
        scenario = detail;

        menu.m308_oddOrEven = buffer;
        drawFlags.m30_partyMemberId[SLOT] = cases[i].member;
        /* Both a slot-indexed lookup and a lookup on the other member give the opposite palette. */
        u8 otherGear = cases[i].gear == 2 ? 3 : 2;
        gameState.m26C_party[SLOT].mA0_gearNum = otherGear;
        gameState.m26C_party[cases[i].member == 4 ? 5 : 4].mA0_gearNum = otherGear;
        gameState.m26C_party[cases[i].member].mA0_gearNum = cases[i].gear;

        /* Reuse the label, but require a fresh palette and texture page on every draw. */
        active->clut = 0;
        memcpy(&before, inactive, sizeof(before));
        nameLabelCalls = (struct NameLabelCalls){ .tpage = 0x120 + i };
        __real_setupCharacterNameLabel(&label, SLOT, cases[i].isGear, 0);

        CHECK(nameLabelCalls.initCount == 1);
        CHECK(nameLabelCalls.initialized == active);
        CHECK(nameLabelCalls.tpageCount == 1);
        CHECK(nameLabelCalls.type == 0 && nameLabelCalls.blend == 0);
        CHECK(nameLabelCalls.x == 0x180 && nameLabelCalls.y == 0);
        CHECK(active->tpage == nameLabelCalls.tpage);
        CHECK(active->clut == cases[i].clut);
        CHECK(nameLabelCalls.setupCount == 1);
        CHECK(nameLabelCalls.setup == active);
        CHECK(label.m7D_oddOrEven == buffer);
        CHECK(memcmp(inactive, &before, sizeof(before)) == 0);
    }
    nameLabelCalls = (struct NameLabelCalls){ 0 };
    textSpriteMode0 = savedMode0;
    textSpriteMode1 = savedMode1;
    scenario = "Name label palettes";
    return 0;
}

static int checkNameLabelRect(u8 slot, u8 isGear, u8 pos) {
    MenuContext_4E0 label = { 0 };
    int width = isGear ? 96 : 72;
    int index = isGear ? slot + 3 : slot;

    /* Require all coordinates, including zero Z, to be written on this call. */
    memset(label.m50_vertex, 0xA5, sizeof(label.m50_vertex));
    nameLabelCalls = (struct NameLabelCalls){ 0 };
    __real_setupCharacterNameLabel(&label, slot, isGear, pos);

    CHECK(nameLabelCalls.setupCount == 1);
    CHECK(nameLabelCalls.setup == &label.m0_polys[0]);
    CHECK(nameLabelCalls.setupX == characterNameLabelX[pos] - width / 2);
    CHECK(nameLabelCalls.setupY == characterNameLabelY[pos]);
    CHECK(nameLabelCalls.w == width);
    CHECK(nameLabelCalls.h == 13);
    CHECK(nameLabelCalls.u == infocardNameU[index] * 4);
    CHECK(nameLabelCalls.v == infocardNameV[index]);

    const SVECTOR* v = label.m50_vertex;
    int left = nameLabelCalls.setupX - 160, top = nameLabelCalls.setupY - 112;
    int right = left + nameLabelCalls.w, bottom = top + nameLabelCalls.h;
    CHECK(v[0].vx == left && v[0].vy == top && v[0].vz == 0);
    CHECK(v[1].vx == right && v[1].vy == top && v[1].vz == 0);
    CHECK(v[2].vx == left && v[2].vy == bottom && v[2].vz == 0);
    CHECK(v[3].vx == right && v[3].vy == bottom && v[3].vz == 0);
    return 0;
}

static int runNameLabelRects(void) {
    /* Each position uses a different party slot, so swapping the indices always fails. */
    static const struct {
        s32 x, y;
        u8 slot;
    } layout[NAME_POSITIONS] = { { 83, 48, 1 }, { 157, 105, 2 }, { 243, 186, 0 } };
    MenuContext_33C flags = { .m30_partyMemberId = { 4, 5, 6 } };
    MenuContext context = { .m33C_drawFlags = &flags };
    MenuContext* savedMenu = gMenuContext;
    struct NameLabelCalls savedCalls = nameLabelCalls;
    const char* savedScenario = scenario;
    s32 savedX[NAME_POSITIONS], savedY[NAME_POSITIONS], savedU[NAME_UVS], savedV[NAME_UVS];
    char detail[80];
    int failed = 0;

    gMenuContext = &context;
    for (int i = 0; i < NAME_POSITIONS; i++) {
        savedX[i] = characterNameLabelX[i];
        savedY[i] = characterNameLabelY[i];
        characterNameLabelX[i] = layout[i].x;
        characterNameLabelY[i] = layout[i].y;
    }
    for (int i = 0; i < NAME_UVS; i++) {
        savedU[i] = infocardNameU[i];
        savedV[i] = infocardNameV[i];
        infocardNameU[i] = 5 + 2 * i;
        infocardNameV[i] = 121 + i;
    }
    for (u8 pos = 0; pos < NAME_POSITIONS; pos++) {
        u8 slot = layout[pos].slot;
        for (u8 isGear = 0; isGear < 2; isGear++) {
            snprintf(detail, sizeof(detail), "%s name, position %d, slot %d",
                     isGear ? "Gear" : "Character", pos, slot);
            scenario = detail;
            failed |= checkNameLabelRect(slot, isGear, pos);
        }
    }
    memcpy(characterNameLabelX, savedX, sizeof(savedX));
    memcpy(characterNameLabelY, savedY, sizeof(savedY));
    memcpy(infocardNameU, savedU, sizeof(savedU));
    memcpy(infocardNameV, savedV, sizeof(savedV));
    gMenuContext = savedMenu;
    nameLabelCalls = savedCalls;
    scenario = savedScenario;
    return failed;
}

static int runSkillsLifecycle(void) {
    static const struct {
        const char* name;
        u8 party[3];
        int arrows;
    } cases[] = {
        { "Skills init with ID 7 and empty slot", { 3, 7, 0xFF }, 0 },
        { "Skills init with ID 8 and empty slot", { 3, 8, 0xFF }, 0 },
        { "Skills init with two eligible members", { 3, 7, 5 }, 1 },
    };
    char detail[80];

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        scenario = cases[i].name;
        inputs = skillTeardownScript;
        inputCount = sizeof(skillTeardownScript);
        nextInput = 0;
        skillCalls = (struct SkillCalls){ 0 };
        drawFlags = (MenuContext_33C){ .m53_draw440 = 1 };
        memcpy(drawFlags.m30_partyMemberId, cases[i].party, sizeof(cases[i].party));
        menu = (MenuContext){ .m33C_drawFlags = &drawFlags };

        initSkillMenu();
        CHECK(skillCalls.page != NULL && menu.m438_skillMenu == skillCalls.page);
        CHECK(skillCalls.sharedAt == 1 && skillCalls.sharedMode == 4);
        CHECK(skillCalls.step == 1); /* No teardown calls before freeSkillMenu. */
        CHECK(skillCalls.arrows == cases[i].arrows);
        if (cases[i].arrows) {
            CHECK(skillCalls.which == 3 && skillCalls.mode == 0);
        } else {
            CHECK(drawFlags.m53_draw440 == 0);
        }
        for (int row = 0; row < SKILL_ROWS; row++) {
            for (int buffer = 0; buffer < 2; buffer++) {
                const POLY_G4* bar = &skillCalls.page->m21D0_bars[row][buffer];
                snprintf(detail, sizeof(detail), "%s, row %d, buffer %d", cases[i].name, row, buffer);
                scenario = detail;
                CHECK(bar->r0 == 0 && bar->g0 == 0xFF && bar->b0 == 0);
                CHECK(bar->r1 == 0 && bar->g1 == 0xFF && bar->b1 == 0);
                CHECK(bar->r2 == 0 && bar->g2 == 0 && bar->b2 == 0);
                CHECK(bar->r3 == 0 && bar->g3 == 0 && bar->b3 == 0);
            }
        }

        scenario = cases[i].name;
        drawFlags.m4D_draw438 = 1;
        freeSkillMenu();
        inputs = NULL;
        CHECK(skillCalls.closeAt == 2 && skillCalls.box == 2);
        CHECK(skillCalls.drawAt == 3 && nextInput == inputCount);
        CHECK(skillCalls.draw438 == 0);
        CHECK(drawFlags.m4D_draw438 == 0);
        CHECK(skillCalls.clearAt == 4 && skillCalls.labelCount == 2);
        CHECK(skillCalls.labelFlags == drawFlags.m4E_drawSkillPageLabels);
        CHECK(skillCalls.sharedAt == 5 && skillCalls.sharedMode == 0x14);
        CHECK(skillCalls.freeAt == 6 && skillCalls.pageFrees == 1);
        free(skillCalls.page);
    }
    return 0;
}

static int checkSkillRows(const MenuContext_438* skills, int learnedRow) {
    for (int row = 0; row < SKILL_ROWS; row++) {
        CHECK(skills->m2596_enabled[row] == (row == learnedRow));
        CHECK(skills->m257C_glyphCount[row] == (row == learnedRow));
        CHECK(skills->m25A3_showBar[row] == 0);
    }
    return 0;
}

static int runSkillsSwitch(void) {
    static MenuStatTable requirements[11];
    static MenuEtherData controlEntries[LEARNED_ENTRY_BASE + 7] = { [LEARNED_ENTRY_BASE] = { .m17_glyph = 1 } };
    static MenuEtherData targetEntries[LEARNED_ENTRY_BASE + 7] = { [LEARNED_ENTRY_BASE + 1] = { .m17_glyph = 2 } };
    static MenuContext_438 skills = { .m2578_skillRequirements = requirements };
    static MenuContext_330 skillData = {
        .m20_perCharacter = { [CONTROL_ID] = controlEntries, [TARGET_ID] = targetEntries },
    };

    memset(&gameState, 0, sizeof(gameState));
    drawFlags = (MenuContext_33C){ .m30_partyMemberId = { CONTROL_ID, 0xFF, TARGET_ID } };
    menu = (MenuContext){ .m330_itemData = &skillData, .m33C_drawFlags = &drawFlags, .m438_skillMenu = &skills };
    gameState.m16C0_abilities[CONTROL_ID].m0_unlockedAbilitiesBitField[0] = 0x8000;
    gameState.m16C0_abilities[TARGET_ID].m0_unlockedAbilitiesBitField[0] = 0x4000;
    memset(skillComboGlyphs, 0xFF, sizeof(skillComboGlyphs));
    for (int row = 0; row < SKILL_ROWS; row++) {
        menu2BitmaskMsbFirst[row] = 0x8000u >> row;
        skillComboGlyphs[row * COMBO_WIDTH] = row + 1;
    }

    scenario = "Skills with no coach rows or pending slot (older state)";
    coach = 1;
    CHECK(pcCoachSkillDraw() == 0);
    coach = 0;

    scenario = "Skills before switch (slot 0, ID 3)";
    setupSkillMenuPage(0);
    if (checkSkillRows(&skills, 0)) {
        return 1;
    }

    scenario = "Skills after switch (slot 2, ID 5)";
    setupSkillMenuPage(TARGET_SLOT);
    return checkSkillRows(&skills, 1);
}

u8 __real_runSkillMenu(u8 slot);
static int runSkillsLoop(void) {
    static const struct {
        const char* name;
        u8 party[3];
        u8 slots[3];
        size_t pages;
    } cases[] = {
        { "Skills skip ID 7", { 3, 7, 5 }, { 0, 2, 0 }, 3 },
        { "Skills skip ID 8", { 3, 8, 5 }, { 0, 2, 0 }, 3 },
        { "Skills switch through ID 4", { 3, 4, 5 }, { 0, 1, 0 }, 3 },
        { "Skills only slot 0 eligible", { 3, 7, 8 }, { 0 }, 1 },
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        scenario = cases[i].name;
        inputs = skillScript;
        inputCount = sizeof(skillScript);
        nextInput = skillPageCount = skillUnloadFrame = skillFreeFrame = 0;
        memset(&gameState, 0, sizeof(gameState));
        drawFlags = (MenuContext_33C){ 0 };
        memcpy(drawFlags.m30_partyMemberId, cases[i].party, sizeof(cases[i].party));
        menu = (MenuContext){ .m330_itemData = &itemData, .m33C_drawFlags = &drawFlags };

        CHECK(__real_runSkillMenu(0) == 1);
        inputs = NULL;
        CHECK(nextInput == inputCount);
        CHECK(skillPageCount == cases[i].pages);
        for (size_t page = 0; page < skillPageCount; page++) {
            CHECK(skillPages[page].frame == page + 1);
            CHECK(skillPages[page].slot == cases[i].slots[page]);
        }
        CHECK(drawFlags.m4D_draw438 == 0);
        CHECK(skillUnloadFrame == inputCount);
        CHECK(skillFreeFrame == inputCount);
    }
    return 0;
}

/* Unlearned on-foot deathblows: 50% shows the percentage bar, 49% stays hidden. */
static int runSkillsThreshold(void) {
    enum { SHOWN_ROW = 2, HIDDEN_ROW = 3, BAR_X = 0xD4, BAR_AT_50 = 27 };
    static MenuStatTable requirements[11];
    static MenuContext_438 skills;
    static MenuContext_330 skillData;
    char rowDetail[64];

    memset(&gameState, 0, sizeof(gameState));
    memset(requirements, 0, sizeof(requirements));
    memset(&skills, 0, sizeof(skills));
    memset(&skillData, 0, sizeof(skillData));
    /* Every per-row flag must be written by the page setup, not left over. */
    memset(skills.m2596_enabled, 0xFF, sizeof(skills.m2596_enabled));
    memset(skills.m25A3_showBar, 0xFF, sizeof(skills.m25A3_showBar));
    memset(skills.m257C_glyphCount, 0xFF, sizeof(skills.m257C_glyphCount));
    memset(skills.m25B0_barOddOrEven, 0xFF, sizeof(skills.m25B0_barOddOrEven));
    skills.m2578_skillRequirements = requirements;
    drawFlags = (MenuContext_33C){ .m30_partyMemberId = { CONTROL_ID, 0xFF, TARGET_ID } };
    menu = (MenuContext){ .m330_itemData = &skillData, .m33C_drawFlags = &drawFlags, .m438_skillMenu = &skills };
    gameState.m16C0_abilities[TARGET_ID].m0_unlockedAbilitiesBitField[0] = 0;
    gameState.m26C_party[TARGET_ID].m90_deathblowProgress[0] = 50;
    requirements[TARGET_ID].m0_requirements[SHOWN_ROW][0] = 100;
    requirements[TARGET_ID].m0_requirements[HIDDEN_ROW][0] = 101;
    memset(skillComboGlyphs, 0xFF, sizeof(skillComboGlyphs));
    for (int row = 0; row < SKILL_ROWS; row++) {
        menu2BitmaskMsbFirst[row] = 0x8000u >> row;
        skillComboGlyphs[row * COMBO_WIDTH] = row + 1;
    }

    scenario = "Skills threshold, 50% row (slot 2, ID 5)";
    setupSkillMenuPage(TARGET_SLOT);
    CHECK(skills.m2596_enabled[SHOWN_ROW] == 1);
    CHECK(skills.m25A3_showBar[SHOWN_ROW] == 1);
    CHECK(skills.m257C_glyphCount[SHOWN_ROW] == 0);
    CHECK(skills.m25B0_barOddOrEven[SHOWN_ROW] == 0);
    CHECK(skills.m21D0_bars[SHOWN_ROW][0].x0 == BAR_X);
    CHECK(skills.m21D0_bars[SHOWN_ROW][0].x1 == BAR_X + BAR_AT_50);
    CHECK(skills.m21D0_bars[SHOWN_ROW][0].x3 == BAR_X + BAR_AT_50);
    for (int row = 0; row < SKILL_ROWS; row++) {
        if (row == SHOWN_ROW) {
            continue;
        }
        snprintf(rowDetail, sizeof(rowDetail), "Skills threshold, hidden row %d (49%% at row 3)", row);
        scenario = rowDetail;
        CHECK(skills.m2596_enabled[row] == 0);
        CHECK(skills.m25A3_showBar[row] == 0);
        CHECK(skills.m257C_glyphCount[row] == 0);
    }
    scenario = "Skills threshold";
    return 0;
}

static int runSkillsPercent(void) {
    static const u16 progress[] = { 9, 0, 0xFFFF, 11, 0, 1, 2 };
    static const u16 mixed[] = { 0, 10, 0xFFFF, 10, 0, 3, 3 };
    static MenuStatTable requirements[11];
    static MenuContext_438 skills;
    char rowDetail[64];

    memset(&gameState, 0, sizeof(gameState));
    memset(requirements, 0, sizeof(requirements));
    memset(&skills, 0, sizeof(skills));
    skills.m2578_skillRequirements = requirements;
    drawFlags = (MenuContext_33C){ .m30_partyMemberId = { CONTROL_ID, 0xFF, TARGET_ID } };
    menu = (MenuContext){ .m33C_drawFlags = &drawFlags, .m438_skillMenu = &skills };

    scenario = "Skills percentage with mixed requirements";
    memcpy(gameState.m26C_party[TARGET_ID].m90_deathblowProgress, progress, sizeof(progress));
    memcpy(requirements[TARGET_ID].m0_requirements[0], mixed, sizeof(mixed));
    /* Zero requirements drop out. The 0xFFFF marker counts for zero, giving (0 + 0 + 100 + 33 + 66) / 5. */
    CHECK(computeSkillLearnPercent(TARGET_SLOT, 0) == 39);

    scenario = "Skills percentage with no requirements";
    memset(requirements, 0, sizeof(requirements));
    CHECK(computeSkillLearnPercent(TARGET_SLOT, 0) == 0);

    memset(&gameState, 0, sizeof(gameState));
    gameState.m26C_party[TARGET_ID].m90_deathblowProgress[0] = 3;
    for (int row = 6; row < SKILL_ROWS; row++) {
        u32 withoutFlag = row == 6 ? 75 : 0;
        snprintf(rowDetail, sizeof(rowDetail), "Skills percentage, row %d", row);
        scenario = rowDetail;
        memset(requirements, 0, sizeof(requirements));
        requirements[TARGET_ID].m0_requirements[row][0] = 4;
        gameState.m22B6_gameFlags = 0;
        CHECK(computeSkillLearnPercent(TARGET_SLOT, row) == withoutFlag);
        gameState.m22B6_gameFlags = 0x2000;
        CHECK(computeSkillLearnPercent(TARGET_SLOT, row) == withoutFlag);
        gameState.m22B6_gameFlags = 0x4000;
        CHECK(computeSkillLearnPercent(TARGET_SLOT, row) == 75);
    }
    scenario = "Skills percentage";
    return 0;
}

/* Call state 2 directly so the page's 50% threshold doesn't hide the smaller values. */
static int runSkillsProgress(void) {
    enum { ROW = 2, BAR_X = 0xD4 };
    static const struct {
        u8 percent;
        u8 codes[3];
        s16 width;
    } cases[] = {
        {   0, { 0xC3, 0x10, 0x10 },  0 },
        {   5, { 0xC3, 0x10, 0x15 },  2 },
        {  42, { 0xC3, 0x14, 0x12 }, 22 },
        /* The hundreds digit consumes 100 before the bar width is calculated. */
        { 100, { 0x11, 0x10, 0x10 },  0 },
    };
    static MenuContext_438 skills;
    u16 image[0x28 * 13];
    char detail[64];

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        u8 buffer = i & 1;
        const POLY_G4* bar = &skills.m21D0_bars[ROW][buffer];
        snprintf(detail, sizeof(detail), "Skills progress, %d%% (buffer %d)", cases[i].percent, buffer);
        scenario = detail;
        memset(&skills, 0, sizeof(skills));
        skills.m25B0_barOddOrEven[ROW] = 0xFF;
        memset(skillPercentCodes, 0xFF, sizeof(skillPercentCodes));
        menu = (MenuContext){ .m308_oddOrEven = buffer, .m438_skillMenu = &skills };

        setupSkillEntryProgress(ROW, 2, image, cases[i].percent);
        for (int digit = 0; digit < 3; digit++) {
            CHECK(skillPercentCodes[digit][0] == cases[i].codes[digit]);
            CHECK(skillPercentCodes[digit][1] == 0);
        }
        CHECK(skills.m25B0_barOddOrEven[ROW] == buffer);
        CHECK(skills.m25A3_showBar[ROW] == 1);
        CHECK(bar->x0 == BAR_X);
        CHECK(bar->x2 == BAR_X);
        CHECK(bar->x1 - bar->x0 == cases[i].width);
        CHECK(bar->x3 - bar->x2 == cases[i].width);
    }
    scenario = "Skills progress";
    return 0;
}

/* Gaps preserve screen positions, while each destination follows the preceding polygons. */
static int runSkillsSparseGlyphs(void) {
    enum { ROW = 12 };
    static const struct {
        u8 position, glyph;
        s16 x;
        u8 offset;
    } expected[] = {
        { 0, 0x21, 212, 0 },
        { 2, 0x32, 244, 2 },
        { 4, 0x43, 276, 3 },
    };
    static MenuContext_438 skills;
    u16 image[0x28 * 13];

    scenario = "Skills sparse learned glyphs (row 12, buffer 1)";
    memset(&skills, 0, sizeof(skills));
    menu = (MenuContext){ .m308_oddOrEven = 1, .m438_skillMenu = &skills };
    memset(skillComboGlyphs, 0xFF, sizeof(skillComboGlyphs));
    for (size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); i++) {
        skillComboGlyphs[ROW * COMBO_WIDTH + expected[i].position] = expected[i].glyph;
    }

    glyphCallCount = 0;
    captureGlyphs = 1;
    setupSkillEntryProgress(ROW, 1, image, 0);
    captureGlyphs = 0;

    CHECK(glyphCallCount == sizeof(expected) / sizeof(expected[0]));
    for (size_t i = 0; i < glyphCallCount; i++) {
        CHECK(glyphCalls[i].glyph == expected[i].glyph);
        CHECK(glyphCalls[i].x == expected[i].x);
        CHECK(glyphCalls[i].y == 187);
        CHECK(glyphCalls[i].polys == &skills.mD80_glyphs[ROW][expected[i].offset]);
        CHECK(glyphCalls[i].oddOrEven == 1);
    }
    CHECK(skills.m2589_glyphOddOrEven[ROW] == 1);
    for (int row = 0; row < SKILL_ROWS; row++) {
        CHECK(skills.m257C_glyphCount[row] == (row == ROW ? 4 : 0));
    }
    return 0;
}

static void drawSkillsAt(int time, int buffer) {
    g_playTimeInVsync = time;
    menu.m308_oddOrEven = buffer;
    menu.m1D4_currentDrawContext = &menu.m6C_drawContexts[buffer];
    skillDraw = (struct SkillDraw){0};
    drawingSkills = 1;
    drawSkillMenu();
    drawingSkills = 0;
}

/* The buttons sit on the row's own line, the small letters and digits three pixels lower. */
static int checkCoachEntryAt(int row, int x, const u8* glyphs, int count) {
    CHECK(skillDraw.count[row] == count);
    for (int i = 0; i < count; i++) {
        const POLY_FT4* p = skillDraw.glyphs[row][i];
        if (i && glyphs[i] < 10 && glyphs[i - 1] >= 10) x += 4;
        CHECK(p->u0 == glyphs[i]);
        CHECK(p->x0 == x && p->y0 == 0x1F + 13 * row + (glyphs[i] < 0x20 ? 3 : 0));
        x += glyphs[i] < 10 ? 8 : 12;
    }
    return 0;
}

static int checkCoachEntry(int row, const u8* glyphs, int count) {
    return checkCoachEntryAt(row, 0xD4, glyphs, count);
}

static int runSkillsCoach(void) {
    static MenuStatTable requirements[11];
    static MenuContext_438 skills = { .m2578_skillRequirements = requirements };
    static MenuEtherData learned[LEARNED_ENTRY_BASE + 7];
    static MenuContext_330 data = { .m20_perCharacter = { [TARGET_ID] = learned } };
    u16 (*needs)[7] = requirements[TARGET_ID].m0_requirements;
    u8* levels = (u8*)&requirements[TARGET_ID] + 0x100;
    GameStateCharacter* member = &gameState.m26C_party[TARGET_ID];
    const unsigned percentages = (1u << 1) | (1u << 4) | (1u << 5) | (1u << 6);
    const unsigned unchanged = (1u << 4) | (1u << 6), hidden = 1u << 2;
    const int start = 237;

    memset(&gameState, 0, sizeof(gameState));
    drawFlags = (MenuContext_33C){ .m30_partyMemberId = { CONTROL_ID, 0xFF, TARGET_ID } };
    menu = (MenuContext){ .m330_itemData = &data, .m33C_drawFlags = &drawFlags, .m438_skillMenu = &skills };
    memset(skillComboGlyphs, 0xFF, sizeof(skillComboGlyphs));
    skillComboGlyphs[0] = 0xF9;
    for (int i = 0; i < SKILL_ROWS; i++) menu2BitmaskMsbFirst[i] = 0x8000u >> i;
    gameState.m16C0_abilities[TARGET_ID].m0_unlockedAbilitiesBitField[0] = 0x8000;
    member->m56_battleCommandLoadout = 4;
    member->m55_deathblowLearnRate = 2;
    member->mA1_deathblowLearnBonus = 1;
    member->m62_Level = 8;
    member->m90_deathblowProgress[0] = 30;
    member->m90_deathblowProgress[5] = 6;
    levels[0] = 255; /* Already learned, so this level never blocks another row. */
    needs[1][0] = 60;
    needs[1][5] = 12;
    needs[2][3] = 5000;
    needs[2][6] = 3;
    levels[2] = 10;
    needs[3][6] = 6;
    needs[4][0] = 30; /* All met. */
    needs[5][0] = 30;
    levels[5] = 14; /* Level alone. */
    needs[6][0] = 30;
    needs[6][1] = 65535; /* Never, even though the average is 50%. */
    for (int i = 7; i < SKILL_ROWS; i++) needs[i][0] = 60;
    GameState before = gameState;

    scenario = "Skills coach off";
    setupSkillMenuPage(TARGET_SLOT);
    MenuContext_438 original = skills;
    drawSkillsAt(start, 0);
    CHECK(skillDraw.names == (percentages | 1) && skillDraw.values == skillDraw.names);
    CHECK(skillDraw.bars == percentages && skillDraw.learned == 1 && !skillDraw.builds);

    scenario = "Skills coach switched on with the page open";
    coach = 1;
    drawSkillsAt(start, 0);
    CHECK(skillDraw.values == (percentages | 1) && skillDraw.bars == unchanged && skillDraw.builds == 14);
    if (checkCoachEntry(1, (u8[]){0xFA, 1, 0}, 3)) return 1;

    scenario = "Skills coach, two bars replaced and one hidden row under question marks";
    hiddenRenderWidth = -1;
    hiddenUploads = 0;
    setupSkillMenuPage(TARGET_SLOT);
    CHECK(hiddenUploads > 0 && ((hiddenRenderWidth | 1) + 3) == 24);
    CHECK(hiddenUploadRect.x == 0x180 && hiddenUploadRect.y == 0x80 + 13 && hiddenUploadRect.w == 24);
    hiddenRenderWidth = -1;
    MenuContext_438 coached = skills;
    coached.m0_names[2] = original.m0_names[2]; /* Only that label, which the game leaves unused. */
    CHECK(!memcmp(&original, &coached, sizeof(skills)));
    menu.m308_oddOrEven = 1;
    setupSkillMenuPage(TARGET_SLOT);
    const MenuContext_4E0* name = &skills.m0_names[2];
    CHECK(name->m7E_stringWidth == 48 && name->m7D_oddOrEven == 1 && !skills.m2596_enabled[2]);
    CHECK(name->m0_polys[1].x0 == 0x5C && name->m0_polys[1].x3 == 0x5C + 48);
    CHECK(name->m0_polys[1].y0 == 0x1F + 13 * 2 && name->m0_polys[1].y3 == 0x1F + 13 * 3);
    drawSkillsAt(start, 1);
    CHECK(skillDraw.names == (percentages | 1 | hidden) && skillDraw.values == (percentages | 1));
    CHECK(skillDraw.learned == 1 && skillDraw.bars == unchanged);
    CHECK(skillDraw.builds == 14 && !skillDraw.count[0] && !skillDraw.count[3]);
    if (checkCoachEntry(1, (u8[]){0xFA, 1, 0}, 3) ||
        checkCoachEntry(2, (u8[]){0xFA, 0xFA, 0xFA, 0xFA, 9, 9, 9}, 7) ||
        checkCoachEntry(5, (u8[]){0x15, 0x1F, 1, 4}, 4)) return 1;
    POLY_FT4* odd = skillDraw.glyphs[2][0];
    drawSkillsAt(start + 1, 0);
    CHECK(skillDraw.builds == 14 && skillDraw.glyphs[2][0] != odd);
    drawSkillsAt(start + 89, 1);
    CHECK(!skillDraw.builds && skillDraw.glyphs[2][0] == odd);

    scenario = "Skills coach, both rows advance together and only the current buffer changes";
    drawSkillsAt(start + 90, 0);
    CHECK(skillDraw.builds == 5 && odd->u0 == 0xFA);
    if (checkCoachEntry(1, (u8[]){0xFA, 0xFB, 2}, 3) ||
        checkCoachEntry(2, (u8[]){0xF9, 1}, 2)) return 1;
    drawSkillsAt(start + 91, 1);
    CHECK(skillDraw.builds == 5 && odd->u0 == 0xF9);
    drawSkillsAt(start + 180, 0);
    if (checkCoachEntry(1, (u8[]){0xFA, 1, 0}, 3) ||
        checkCoachEntry(2, (u8[]){0x15, 0x1F, 1, 0}, 4)) return 1;
    CHECK(!memcmp(&before, &gameState, sizeof(before)));

    scenario = "Skills coach, only the first of two reachable hidden rows";
    POLY_FT4* even = skillDraw.glyphs[2][0];
    levels[2] = 8;
    needs[2][3] = 300;
    setupSkillMenuPage(TARGET_SLOT);
    CHECK(even->u0 == 0x15 && odd->u0 == 0xF9); /* Page setup writes neither set. */
    drawSkillsAt(start + 181, 1);
    CHECK(!skillDraw.count[3] && even->u0 == 0x15);
    if (checkCoachEntry(2, (u8[]){0xFA, 0xFA, 0xFA, 0xFA, 1, 0, 0}, 7)) return 1;

    scenario = "Skills coach, no hidden row after a blocking level or a skill ready to learn";
    levels[1] = 9;
    setupSkillMenuPage(TARGET_SLOT);
    drawSkillsAt(start + 182, 0);
    CHECK(skillDraw.count[1] && !skillDraw.count[2] && !skillDraw.count[3]);
    levels[1] = 255;
    setupSkillMenuPage(TARGET_SLOT);
    drawSkillsAt(start + 183, 1);
    CHECK(!skillDraw.count[1] && !skillDraw.count[2] && (skillDraw.bars & 2));
    levels[1] = 8;
    needs[1][0] = 30;
    needs[1][5] = 6;
    setupSkillMenuPage(TARGET_SLOT);
    drawSkillsAt(start + 184, 0);
    CHECK(!skillDraw.count[1] && !skillDraw.count[2] && (skillDraw.bars & 2));

    scenario = "Skills coach, a row too wide for its percentage starts further left";
    member->m90_deathblowProgress[3] = 5000;
    needs[1][3] = 5300; /* Four buttons and three digits. */
    needs[1][5] = 0;
    setupSkillMenuPage(TARGET_SLOT);
    drawSkillsAt(start + 185, 1);
    CHECK((skillDraw.values & 2) && !(skillDraw.bars & 2));
    if (checkCoachEntryAt(1, 0x110 - 76, (u8[]){0xFA, 0xFA, 0xFA, 0xFA, 1, 0, 0}, 7)) return 1;
    member->m90_deathblowProgress[3] = 0;
    needs[1][3] = 0;
    needs[1][5] = 6;

    scenario = "Skills coach, the last six need the game flag";
    for (int i = 7; i < SKILL_ROWS; i++) CHECK(!skillDraw.count[i]);
    gameState.m22B6_gameFlags = 0x4000;
    setupSkillMenuPage(TARGET_SLOT);
    drawSkillsAt(start + 186, 1);
    CHECK(skillDraw.names == (percentages | 1 | 0x1F80));
    CHECK(!(skillDraw.bars & 0x1F80) && (skillDraw.values & 0x1F80) == 0x1F80);
    for (int i = 7; i < SKILL_ROWS; i++) {
        if (checkCoachEntry(i, (u8[]){0xFA, 1, 0}, 3)) return 1;
    }

    scenario = "Skills coach follows learning rate changes with the page open";
    learningRate = 400;
    drawSkillsAt(start + 187, 0);
    for (int i = 7; i < SKILL_ROWS; i++) {
        if (checkCoachEntry(i, (u8[]){0xFA, 3}, 2)) return 1;
    }
    drawSkillsAt(start + 188, 1);
    for (int i = 7; i < SKILL_ROWS; i++) {
        if (checkCoachEntry(i, (u8[]){0xFA, 3}, 2)) return 1;
    }
    learningRate = 0;
    drawSkillsAt(start + 189, 0);
    CHECK(skillDraw.bars == (percentages | 0x1F80) && skillDraw.values == skillDraw.names);
    learningRate = 200;
    drawSkillsAt(start + 190, 1);
    for (int i = 7; i < SKILL_ROWS; i++) {
        if (checkCoachEntry(i, (u8[]){0xFA, 5}, 2)) return 1;
    }
    learningRate = 100;
    coach = 0;
    drawSkillsAt(start + 191, 0);
    CHECK(skillDraw.bars == (percentages | 0x1F80) && skillDraw.values == skillDraw.names);
    return 0;
}

static int runGoldDigits(void) {
    enum { X = 37, Y = 53 };
    static const struct GoldCase {
        s32 amount;
        u8 display[9];
        size_t digits;
        s32 length;
    } cases[] = {
        { 1010, { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 1, 0, 1, 0 }, 4, 5 },
        {    0, { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0 }, 1, 2 },
        {    7, { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 7 }, 1, 2 },
    };
    static const u8 polyIndices[] = { 0, 2, 3, 4 };
    const size_t caseCount = sizeof(cases) / sizeof(cases[0]);
    MenuContext_340 gold = { .m320_goldPolyLength = 3, .m324_oddOrEven = 1 };
    MenuContext_33C flags = { 0 };
    MenuContext context = { .m33C_drawFlags = &flags, .m340_gold = &gold };
    MenuContext* savedMenu = gMenuContext;
    s32 savedGold = gameState.m1924_gold;
    u32 fonts[2] = { 0 };
    char detail[64];

    /* Reuse the gold storage across redraws. Two passes put each amount on both buffers. */
    for (size_t draw = 0; draw < 2 * caseCount; draw++) {
        const struct GoldCase* c = &cases[draw % caseCount];
        int buffer = draw & 1;
        snprintf(detail, sizeof(detail), "Gold %d (buffer %d)", c->amount, buffer);
        scenario = detail;
        context.m2DC_font = &fonts[buffer];
        context.m308_oddOrEven = buffer;
        flags.m5_drawGold = 0;
        gMenuContext = &context;
        gameState.m1924_gold = c->amount;
        glyphCallCount = 0;
        captureGlyphs = 1;
        updateGoldPolys(X, Y);
        captureGlyphs = 0;
        gameState.m1924_gold = savedGold;
        gMenuContext = savedMenu;

        CHECK(memcmp(context.m31C_stringDisplayBuffer, c->display, sizeof(c->display)) == 0);
        CHECK(glyphCallCount == c->digits + 1);
        for (size_t i = 0; i < glyphCallCount; i++) {
            const struct GlyphCall* call = &glyphCalls[i];
            CHECK(call->font == &fonts[buffer]);
            CHECK(call->oddOrEven == buffer);
            CHECK(call->y == Y);
            CHECK(call->scale == 0x1000);
            if (i < c->digits) {
                int column = 9 - c->digits + i;
                CHECK(call->glyph == c->display[column]);
                CHECK(call->x == X + column * 8);
                CHECK(call->polys == &gold.m0_goldPolys[polyIndices[i]]);
            } else {
                CHECK(call->glyph == 0x10);
                CHECK(call->x == X + 80);
                CHECK(call->polys == &gold.m2D0_goldUnit);
            }
        }
        CHECK(gold.m320_goldPolyLength == c->length);
        CHECK(flags.m5_drawGold == 1);
        CHECK(gold.m324_oddOrEven == buffer);
    }
    scenario = "Gold digits";
    return 0;
}

static int runStatusSwitch(void) {
    static MenuWeaponStats weapons[] = { [1] = { .mC_power = 9 }, [2] = { .mC_power = 2 } };
    static MenuAccessoryStats accessories[1];
    static MenuContext_330 statusData = { .m0_weaponStats = weapons, .m4_accessoryData = accessories };
    static const u16 expected[] = { 12, 60, 6, 4, 3, 2, 5 };

    scenario = "Status opening on slot 0, ID 3";
    inputs = statusScript;
    inputCount = sizeof(statusScript);
    nextInput = 0;
    memset(&gameState, 0, sizeof(gameState));
    drawFlags = (MenuContext_33C){ .m30_partyMemberId = { CONTROL_ID, 0xFF, TARGET_ID } };
    menu = (MenuContext){
        .m330_itemData = &statusData,
        .m33C_drawFlags = &drawFlags,
        .m4DC_currentlySelectedCharacter = 0,
    };
    gameState.m26C_party[CONTROL_ID] = (GameStateCharacter){
        .m56_battleCommandLoadout = 0, .m6A_weaponModifier = { 1 },
        .m58_attack = 30, .m5E_hitPercentage = 80, .m59_defence = 20, .m5F_evadePercentage = 12,
        .m5B_ether = 15, .m5C_etherDefence = 11, .m5A_agility = 8,
    };
    gameState.m26C_party[TARGET_ID] = (GameStateCharacter){
        .m56_battleCommandLoadout = 0, .m6A_weaponModifier = { 2 },
        .m58_attack = 10, .m5E_hitPercentage = 60, .m59_defence = 6, .m5F_evadePercentage = 4,
        .m5B_ether = 3, .m5C_etherDefence = 2, .m5A_agility = 5,
    };
    gameState.m26C_party[TARGET_ID].m4_weaponSlots[0].m0_weaponPower = 55;
    memset(statusData.mB8_computedStats, 0xFF, sizeof(expected));

    CHECK(openStatusMenu() == 1);
    CHECK(nextInput == inputCount);
    scenario = "Status after Cancel (slot 2, ID 5)";
    return checkStatusSnapshot(expected, 2);
}

static int runStatusCaps(void) {
    static const struct {
        const char* name;
        u8 agilityBonus;
        int drives;
        u16 expected[7];
    } cases[] = {
        { "Status caps, agility total 20", 2, 0, { 250, 99, 250, 99, 250, 250, 20 } },
        { "Status caps, agility total 21 with drives off", 3, 0, { 250, 99, 250, 99, 250, 250, 16 } },
        { "Status caps, agility total 21 with drives on", 3, 1, { 250, 99, 250, 99, 250, 250, 20 } },
    };
    GameStateCharacter character = {
        .m56_battleCommandLoadout = 0,
        .m4_weaponSlots = { { .m0_weaponPower = 100 } },
        .m58_attack = 180, .m59_defence = 180, .m5B_ether = 180, .m5C_etherDefence = 180,
        .m28_attackBonus = 0, .m29_defenceBonus = 80, .m2B_etherBonus = 80, .m2C_etherDefenceBonus = 80,
        .m2D_accessoryDefence = 4,
        .m5E_hitPercentage = 90, .m5F_evadePercentage = 90, .m2E_hitBonus = 12, .m2F_evadeBonus = 12,
        .m5A_agility = 18,
    };
    GameStateCharacter savedCharacter = gameState.m26C_party[TARGET_ID];
    int savedDrives = drivesEnabled;

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        MenuContext_330 statusData = { 0 };
        char statDetail[80];

        character.m2A_agilityBonus = cases[i].agilityBonus;
        gameState.m26C_party[TARGET_ID] = character;
        drivesEnabled = cases[i].drives;
        setupStatusMenuForCharacter2(&statusData, TARGET_ID);
        gameState.m26C_party[TARGET_ID] = savedCharacter;
        drivesEnabled = savedDrives;

        for (size_t stat = 0; stat < sizeof(cases[i].expected) / sizeof(cases[i].expected[0]); stat++) {
            snprintf(statDetail, sizeof(statDetail), "%s, stat %zu", cases[i].name, stat);
            scenario = statDetail;
            CHECK(statusData.mB8_computedStats[stat] == cases[i].expected[stat]);
        }
    }
    scenario = "Status caps";
    return 0;
}

typedef struct {
    s32 cursor, offset, id;
} ListExpect;

/* 17 contiguous synthetic entries (IDs 20..36); the script's selections must match expected. */
static int runListScript(const char* name, const u8* script, size_t frames,
                         const ListExpect* expected, size_t expectedCount) {
    static MenuUsableItem listItems[FIRST_LIST_ID + LIST_ITEMS];
    static MenuContext_330 listData = { .m1C_usableItems = listItems };
    static MenuContext_42C listMenu;
    u8 initialIds[sizeof(gameState.m2026_inventory0Ids)] = { 0 };
    u8 initialCounts[sizeof(gameState.m1F90_inventory0Counts)] = { 0 };
    char frameDetail[96];

    scenario = name;
    inputs = script;
    inputCount = frames;
    nextInput = selectionCount = 0;
    for (int slot = 0; slot < LIST_ITEMS; slot++) {
        initialIds[slot] = FIRST_LIST_ID + slot;
        initialCounts[slot] = slot + 1;
    }
    gameState = (GameState){ 0 };
    memcpy(gameState.m2026_inventory0Ids, initialIds, sizeof(initialIds));
    memcpy(gameState.m1F90_inventory0Counts, initialCounts, sizeof(initialCounts));
    drawFlags = (MenuContext_33C){ 0 };
    listMenu = (MenuContext_42C){ 0 };
    menu = (MenuContext){ .m330_itemData = &listData, .m33C_drawFlags = &drawFlags, .m42C_itemMenu = &listMenu };

    CHECK(openItemMenu() == 1);
    CHECK(nextInput == inputCount);
    CHECK(selectionCount == expectedCount);
    for (size_t frame = 0; frame < selectionCount; frame++) {
        snprintf(frameDetail, sizeof(frameDetail), "%s, frame %zu", name, frame + 1);
        scenario = frameDetail;
        CHECK(listSelections[frame].frame == frame + 1);
        CHECK(listSelections[frame].cursor == expected[frame].cursor);
        CHECK(listSelections[frame].page * 2 == expected[frame].offset);
        CHECK(listSelections[frame].id == expected[frame].id);
        CHECK(listSelections[frame].showSelected == (expected[frame].id >= 0));
    }
    snprintf(frameDetail, sizeof(frameDetail), "%s, inventory after Cancel", name);
    scenario = frameDetail;
    CHECK(memcmp(gameState.m2026_inventory0Ids, initialIds, sizeof(initialIds)) == 0);
    CHECK(memcmp(gameState.m1F90_inventory0Counts, initialCounts, sizeof(initialCounts)) == 0);
    scenario = name;
    return 0;
}

static int runItemList(void) {
    /* Selection is presented before processing each frame's button. */
    static const ListExpect expected[] = {
        { 0, 0, 20 }, { 2, 0, 22 }, { 4, 0, 24 }, { 6, 0, 26 },
        { 8, 0, 28 }, { 10, 0, 30 }, { 12, 0, 32 }, { 14, 0, 34 },
        { 14, 2, 36 }, { 14, 2, 36 }, { 15, 2, -1 }, { 15, 2, -1 }, { 14, 2, 36 },
    };
    return runListScript("Item list last row", listScript, sizeof(listScript),
                         expected, sizeof(expected) / sizeof(expected[0]));
}

/* openItemMenu's page-- branches: Up keeps the cursor, Left lands on cursor 1. */
static int runItemListBackward(void) {
    /* Frame N shows the state after N-1 buttons; the Cancel frame shows the last. */
    static const ListExpect expected[] = {
        { 0, 0, 20 },
        /* DOWN x9: the eighth crosses to offset 2, the ninth clamps on the last page. */
        { 2, 0, 22 }, { 4, 0, 24 }, { 6, 0, 26 }, { 8, 0, 28 },
        { 10, 0, 30 }, { 12, 0, 32 }, { 14, 0, 34 }, { 14, 2, 36 }, { 14, 2, 36 },
        /* UP x7 within offset 2; the last is the in-page control from 2 to 0 (22, not 20). */
        { 12, 2, 34 }, { 10, 2, 32 }, { 8, 2, 30 }, { 6, 2, 28 },
        { 4, 2, 26 }, { 2, 2, 24 }, { 0, 2, 22 },
        /* UP crosses to the first page with cursor 0; UP again clamps. */
        { 0, 0, 20 }, { 0, 0, 20 },
        /* DOWN, then an in-page UP back to the top. */
        { 2, 0, 22 }, { 0, 0, 20 },
        /* DOWN x7 and DOWN back to offset 2, then UP x7 to its top row. */
        { 2, 0, 22 }, { 4, 0, 24 }, { 6, 0, 26 }, { 8, 0, 28 },
        { 10, 0, 30 }, { 12, 0, 32 }, { 14, 0, 34 }, { 14, 2, 36 },
        { 12, 2, 34 }, { 10, 2, 32 }, { 8, 2, 30 }, { 6, 2, 28 },
        { 4, 2, 26 }, { 2, 2, 24 }, { 0, 2, 22 },
        /* LEFT crosses to the first page with cursor 1 (21, not 20), LEFT to 0, LEFT clamps. */
        { 1, 0, 21 }, { 0, 0, 20 }, { 0, 0, 20 },
    };
    _Static_assert(sizeof(expected) / sizeof(expected[0]) == sizeof(boundaryScript),
                   "one selection per frame, Cancel included");
    return runListScript("Item list first-page boundary", boundaryScript, sizeof(boundaryScript),
                         expected, sizeof(expected) / sizeof(expected[0]));
}

/* openItemMenu's L2/R2 branches: the page jumps by 8 and clamps, the cursor stays, the selection redraws. */
static int runItemListPageJumps(void) {
    /* Frame N shows the state after N-1 buttons; the Cancel frame shows the last. */
    static const ListExpect expected[] = {
        { 0, 0, 20 },
        /* DOWN x7 to the first page's last row. */
        { 2, 0, 22 }, { 4, 0, 24 }, { 6, 0, 26 }, { 8, 0, 28 },
        { 10, 0, 30 }, { 12, 0, 32 }, { 14, 0, 34 },
        /* R2 clamps at itemListMaxPage 1 keeping cursor 14; R2 again stays. */
        { 14, 2, 36 }, { 14, 2, 36 },
        /* L2 clamps at page 0 keeping cursor 14; L2 again stays. */
        { 14, 0, 34 }, { 14, 0, 34 },
    };
    _Static_assert(sizeof(expected) / sizeof(expected[0]) == sizeof(pageJumpScript),
                   "one selection per frame, Cancel included");
    if (runListScript("Item list page jumps", pageJumpScript, sizeof(pageJumpScript),
                      expected, sizeof(expected) / sizeof(expected[0]))) {
        return 1;
    }
    CHECK(itemListMaxPage == 1);
    return 0;
}

/* openItemMenu's Confirm pair on two slots: swapInventorySlots, then the redrawn first page. */
static void setupItemListSwap(const char* name, const u8* script, size_t frames,
                              const u8* ids, const u8* counts) {
    static MenuUsableItem swapItems[FIRST_LIST_ID + LIST_ITEMS];
    static MenuContext_330 swapData = { .m1C_usableItems = swapItems };
    static MenuContext_42C swapMenu;

    scenario = name;
    inputs = script;
    inputCount = frames;
    nextInput = selectionCount = 0;
    recipientWindowHits = partyCardHits = 0;
    for (int id = FIRST_LIST_ID; id < FIRST_LIST_ID + LIST_ITEMS; id++) {
        /* Field-usable, so a same-slot Confirm would open useItemOnParty's recipient window. */
        swapItems[id] = (MenuUsableItem){ .m6_flags = 0x80, .m8_amount = 1, .mA_flags = 0x8000 };
    }
    gameState = (GameState){ 0 };
    memcpy(gameState.m2026_inventory0Ids, ids, sizeof(gameState.m2026_inventory0Ids));
    memcpy(gameState.m1F90_inventory0Counts, counts, sizeof(gameState.m1F90_inventory0Counts));
    drawFlags = (MenuContext_33C){ 0 };
    swapMenu = (MenuContext_42C){ 0 };
    menu = (MenuContext){ .m330_itemData = &swapData, .m33C_drawFlags = &drawFlags, .m42C_itemMenu = &swapMenu };
}

static int drawnHint(s32 page) {
    hintQuads = 0;
    hintPicture = 0;
    pcComfortHintDraw(page);
    int quads = hintQuads;
    hintQuads = -1;
    return quads;
}

/* What Square does stands on the Item page (its button and one line), on an empty slot too, while
 * Comfort buttons are on; the item's own lines are the same with it and without it. */
static int runItemHint(void) {
    enum {
        ITEM_CURSOR = 0, EMPTY_CURSOR = 1,
#if VERSION_JP
        OWN_SQUARE_PIC = 0xFA, OTHER_SQUARE_PIC = 0xFB,
#else
        OWN_SQUARE_PIC = 0xFB, OTHER_SQUARE_PIC = 0xFA,
#endif
    };
    u8 ids[sizeof(gameState.m2026_inventory0Ids)] = { FIRST_LIST_ID }, counts[sizeof(ids)] = { 7 };
    MenuContext_42C without;
    setupItemListSwap("Item page's hint", NULL, 0, ids, counts);
    menuSquare = 7;
    promptSwap = 0;
    setupItemMenuSelection(ITEM_CURSOR, 0);
    without = *menu.m42C_itemMenu;
    CHECK(!drawnHint(PC_COMFORT_ITEM));
    /* Switching Comfort buttons on with the page open draws the hint without moving the cursor,
     * and uploads it outside the description row (y=0x4E). */
    itemHintUploads = 0;
    menuComfort = 1;
    CHECK(drawnHint(PC_COMFORT_ITEM) == 2 && hintPicture == OWN_SQUARE_PIC);
    CHECK(itemHintUploads == 1 && itemHintUploadRect.y != 0x4E);
    CHECK(menu.m42C_itemMenu->m1194_showSelected && !memcmp(&without, menu.m42C_itemMenu, sizeof(without)));
    /* Switching the button scheme updates the pictured button on both buffers without moving. */
    promptSwap = 1;
    menu.m308_oddOrEven = 0;
    CHECK(drawnHint(PC_COMFORT_ITEM) == 2 && hintPicture == OTHER_SQUARE_PIC);
    menu.m308_oddOrEven = 1;
    CHECK(drawnHint(PC_COMFORT_ITEM) == 2 && hintPicture == OTHER_SQUARE_PIC);
    promptSwap = 0;
    menu.m308_oddOrEven = 0;
    CHECK(drawnHint(PC_COMFORT_ITEM) == 2 && hintPicture == OWN_SQUARE_PIC);
    setupItemMenuSelection(ITEM_CURSOR, 0);
    CHECK(menu.m42C_itemMenu->m1194_showSelected && !memcmp(&without, menu.m42C_itemMenu, sizeof(without)));
    CHECK(drawnHint(PC_COMFORT_ITEM) == 2 && !drawnHint(PC_COMFORT_EQUIP));
    setupItemMenuSelection(EMPTY_CURSOR, 0);
    CHECK(!menu.m42C_itemMenu->m1194_showSelected && drawnHint(PC_COMFORT_ITEM) == 2);
    menuComfort = 0;
    CHECK(!drawnHint(PC_COMFORT_ITEM));
    setupItemMenuSelection(EMPTY_CURSOR, 0);
    menuComfort = 1;
    CHECK(drawnHint(PC_COMFORT_ITEM) == 2 && hintPicture == OWN_SQUARE_PIC);
    menuComfort = 0;
    return 0;
}

static int runItemListSwap(void) {
    enum { SWAP_SLOT = 16, SWAP_CONFIRM_FRAME = 10, CROSS_FRAME = 18 };
    /* Frame N shows the state after N-1 buttons. The first Confirm keeps prevCursor, so frame 11 has none. */
    static const struct {
        size_t frame;
        ListExpect at;
    } expected[] = {
        { 1, { 0, 0, 20 } }, { 2, { 2, 0, 22 } }, { 3, { 4, 0, 24 } }, { 4, { 6, 0, 26 } },
        { 5, { 8, 0, 28 } }, { 6, { 10, 0, 30 } }, { 7, { 12, 0, 32 } }, { 8, { 14, 0, 34 } },
        { 9, { 14, 2, 36 } }, { 10, { 14, 2, 36 } },
        /* UP x7 within offset 2 with the swap pending, then UP to the first page. */
        { 12, { 12, 2, 34 } }, { 13, { 10, 2, 32 } }, { 14, { 8, 2, 30 } }, { 15, { 6, 2, 28 } },
        { 16, { 4, 2, 26 } }, { 17, { 2, 2, 24 } }, { 18, { 0, 2, 22 } }, { 19, { 0, 0, 20 } },
        /* After the swap: slot 0 now holds ID 36, not the stale 20. */
        { 20, { 0, 0, 36 } },
    };
    u8 initialIds[sizeof(gameState.m2026_inventory0Ids)] = { 0 };
    u8 initialCounts[sizeof(gameState.m1F90_inventory0Counts)] = { 0 };
    char frameDetail[96];
    const char* name = "Item list swap across pages";

    memset(swapGlyphAtDraw, 0xFF, sizeof(swapGlyphAtDraw));
    for (int slot = 0; slot < LIST_ITEMS; slot++) {
        initialIds[slot] = FIRST_LIST_ID + slot;
        initialCounts[slot] = slot + 1;
    }
    setupItemListSwap(name, swapScript, sizeof(swapScript), initialIds, initialCounts);

    CHECK(openItemMenu() == 1);
    CHECK(nextInput == inputCount);
    CHECK(selectionCount == sizeof(expected) / sizeof(expected[0]));
    for (size_t i = 0; i < selectionCount; i++) {
        snprintf(frameDetail, sizeof(frameDetail), "%s, selection %zu", name, i + 1);
        scenario = frameDetail;
        CHECK(listSelections[i].frame == expected[i].frame);
        CHECK(listSelections[i].cursor == expected[i].at.cursor);
        CHECK(listSelections[i].page * 2 == expected[i].at.offset);
        CHECK(listSelections[i].id == expected[i].at.id);
        CHECK(listSelections[i].showSelected == 1);
    }
    /* The swap pointer: hidden until the first Confirm's frame updates it, shown on offset 2 through
     * the frame that crosses to offset 0, hidden by the second Confirm's frame (swap 16 still pending
     * when its glyph update ran, since swap resets after it). */
    for (size_t frame = 1; frame <= sizeof(swapScript); frame++) {
        snprintf(frameDetail, sizeof(frameDetail), "%s, swap pointer at draw %zu", name, frame);
        scenario = frameDetail;
        u8 shown = frame > SWAP_CONFIRM_FRAME + 1 && frame <= CROSS_FRAME + 1;
        CHECK(swapGlyphAtDraw[frame - 1] == shown);
    }
    scenario = name;
    CHECK(drawFlags.m50_draw444[1] == 0); /* freeMenuPointerGlyph on exit */

    snprintf(frameDetail, sizeof(frameDetail), "%s, inventory after Cancel", name);
    scenario = frameDetail;
    CHECK(gameState.m2026_inventory0Ids[0] == FIRST_LIST_ID + SWAP_SLOT);
    CHECK(gameState.m1F90_inventory0Counts[0] == SWAP_SLOT + 1);
    CHECK(gameState.m2026_inventory0Ids[SWAP_SLOT] == FIRST_LIST_ID);
    CHECK(gameState.m1F90_inventory0Counts[SWAP_SLOT] == 1);
    for (size_t slot = 1; slot < sizeof(initialIds); slot++) {
        if (slot != SWAP_SLOT) {
            CHECK(gameState.m2026_inventory0Ids[slot] == initialIds[slot]);
            CHECK(gameState.m1F90_inventory0Counts[slot] == initialCounts[slot]);
        }
    }

    /* useItemOnParty never ran: no recipient window, no party cards (pcMenuChild aborts if reached). */
    scenario = name;
    CHECK(recipientWindowHits == 0);
    CHECK(partyCardHits == 0);
    return 0;
}

static int runItemListSwapCancel(void) {
    static const u8 initialIds[sizeof(gameState.m2026_inventory0Ids)] = { 20, 21, 22 };
    static const u8 initialCounts[sizeof(gameState.m1F90_inventory0Counts)] = { 2, 4, 7 };
    static const u8 finalIds[sizeof(initialIds)] = { 20, 22, 21 };
    static const u8 finalCounts[sizeof(initialCounts)] = { 2, 7, 4 };
    const char* name = "Item list cancel and restart swap";
    char frameDetail[96];

    setupItemListSwap(name, swapCancelScript, sizeof(swapCancelScript), initialIds, initialCounts);
    CHECK(openItemMenu() == 1);
    CHECK(nextInput == inputCount);

    /* Draw runs before processing the button. The inventory changes only after input 6. */
    for (size_t frame = 0; frame < sizeof(swapCancelScript); frame++) {
        snprintf(frameDetail, sizeof(frameDetail), "%s, before input %zu", name, frame + 1);
        scenario = frameDetail;
        const u8* ids = frame == 6 ? finalIds : initialIds;
        const u8* counts = frame == 6 ? finalCounts : initialCounts;
        CHECK(memcmp(swapCancelInventoryAtDraw[frame].ids, ids, sizeof(initialIds)) == 0);
        CHECK(memcmp(swapCancelInventoryAtDraw[frame].counts, counts, sizeof(initialCounts)) == 0);
    }

    scenario = name;
    CHECK(memcmp(gameState.m2026_inventory0Ids, finalIds, sizeof(finalIds)) == 0);
    CHECK(memcmp(gameState.m1F90_inventory0Counts, finalCounts, sizeof(finalCounts)) == 0);
    CHECK(recipientWindowHits == 0);
    CHECK(partyCardHits == 0);
    return 0;
}

static int runItemSort(u8 square) {
    enum { SLOTS = sizeof(gameState.m2026_inventory0Ids) };
    const u8 first[] = { square == 6 ? 7 : 6, CONFIRM, square, CANCEL };
    const u8 later[] = { DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, R2, square, CANCEL };
    const u8 byName[] = { R2, square, CANCEL };
    const u8 press[] = { square, CANCEL };
    const u8 picker[] = { DOWN, square, CANCEL, IDLE };
    const u8 ids[SLOTS] = {22, 20, 21}, counts[SLOTS] = {7, 2, 4};
    const u8 empty[SLOTS] = {0};
    GameState before;
    menuSquare = square;
    menuComfort = 1;

    /* Triangle was decoded before F1 changed the layout during the draw. */
    const u8 change[] = { square == 6 ? 7 : 6, CANCEL };
    setupItemListSwap("Triangle during a layout change", change, sizeof change, ids, counts);
    observeItemPage();
    flipSquare = 1;
    CHECK(openItemMenu() == 1 && nextInput == inputCount);
    flipSquare = 0;
    menuSquare = square;
    CHECK(soundCount == 0 && !memcmp(gameState.m2026_inventory0Ids, ids, SLOTS));
    CHECK(!memcmp(gameState.m1F90_inventory0Counts, counts, SLOTS));

    /* The other layout's number does nothing. One Cancel exits only if Square put the item down. */
    setupItemListSwap("Square with an item picked up", first, sizeof first, ids, counts);
    observeItemPage();
    CHECK(openItemMenu() == 1 && nextInput == inputCount);
    CHECK(soundCount == 1 && lastSound == 2);
    CHECK(thumbUpdates == 2 && selectionCount == 2);
    CHECK(listSelections[0].id == 22 && listSelections[1].id == 20);
    CHECK(listSelections[1].frame == 4 && listSelections[1].cursor == 0 && listSelections[1].page == 0);
    CHECK(!memcmp(gameState.m2026_inventory0Ids, (u8[SLOTS]){20, 21, 22}, SLOTS));
    CHECK(!memcmp(gameState.m1F90_inventory0Counts, (u8[SLOTS]){2, 4, 7}, SLOTS));
    CHECK(recipientWindowHits == 0 && partyCardHits == 0);

    /* A gap before the last item puts it at page 8, cursor 14. Packing leaves just page 1. */
    u8 sparseIds[SLOTS] = {0}, sparseCounts[SLOTS] = {0};
    u8 kindIds[SLOTS] = {0}, kindCounts[SLOTS] = {0};
    for (int i = 0; i < LIST_ITEMS; i++) {
        int slot = i == 0 ? 30 : LIST_ITEMS - 1 - i;
        sparseIds[slot] = kindIds[i] = FIRST_LIST_ID + i;
        sparseCounts[slot] = kindCounts[i] = i + 1;
    }
    setupItemListSwap("Square on the last page", later, sizeof later, sparseIds, sparseCounts);
    observeItemPage();
    CHECK(openItemMenu() == 1 && nextInput == inputCount);
    CHECK(soundCount == 1 && lastSound == 2);
    CHECK(thumbUpdates == 3 && itemListMaxPage == 1 && itemListScrollStep == 0x1068);
    CHECK(selectionCount == sizeof later);
    CHECK(listSelections[8].page == 8 && listSelections[8].cursor == 14 && listSelections[8].id == 20);
    CHECK(listSelections[9].page == 1 && listSelections[9].cursor == 14 && listSelections[9].id == 36);
    CHECK(!memcmp(gameState.m2026_inventory0Ids, kindIds, SLOTS));
    CHECK(!memcmp(gameState.m1F90_inventory0Counts, kindCounts, SLOTS));

    setupItemListSwap("Square on an ordered page", byName, sizeof byName, kindIds, kindCounts);
    observeItemPage();
    CHECK(openItemMenu() == 1 && nextInput == inputCount);
    CHECK(soundCount == 1 && lastSound == 2);
    CHECK(thumbUpdates == 3 && selectionCount == 3);
    CHECK(listSelections[1].page == 1 && listSelections[1].id == 22);
    CHECK(listSelections[2].page == 1 && listSelections[2].cursor == 0 && listSelections[2].id == 34);
    for (int i = 0; i < LIST_ITEMS; i++) {
        CHECK(gameState.m2026_inventory0Ids[i] == kindIds[LIST_ITEMS - 1 - i]);
        CHECK(gameState.m1F90_inventory0Counts[i] == kindCounts[LIST_ITEMS - 1 - i]);
    }

    setupItemListSwap("Square with no items", press, sizeof press, empty, empty);
    observeItemPage();
    memcpy(&before, &gameState, sizeof before);
    CHECK(openItemMenu() == 1 && nextInput == inputCount);
    CHECK(soundCount == 1 && lastSound == 4);
    CHECK(thumbUpdates == 1 && selectionCount == 1 && itemListMaxPage == 0);
    CHECK(!memcmp(&gameState, &before, sizeof before));

    setupPicker("Square in the recipient picker", picker, sizeof picker, WOUNDED_HP);
    observeItemPage();
    memcpy(&before, &gameState, sizeof before);
    CHECK(useItemOnParty(0, INVENTORY_SLOT) == 0 && nextInput == inputCount);
    CHECK(soundCount == 0 && thumbUpdates == 0);
    CHECK(!memcmp(&gameState, &before, sizeof before));

    menuComfort = 0;
    setupItemListSwap("Square with sorting off", press, sizeof press, ids, counts);
    observeItemPage();
    memcpy(&before, &gameState, sizeof before);
    CHECK(openItemMenu() == 1 && nextInput == inputCount);
    CHECK(soundCount == 0 && thumbUpdates == 1 && selectionCount == 1);
    CHECK(!memcmp(&gameState, &before, sizeof before));
    return 0;
}

static int runItemQuantities(const char* name, const u8 ids[QUANTITY_CELLS],
                             const u8 quantities[QUANTITY_CELLS], const u8 enabled[QUANTITY_CELLS]) {
    static MenuUsableItem quantityItems[FIRST_LIST_ID + LIST_ITEMS];
    static MenuContext_330 quantityData = { .m1C_usableItems = quantityItems };
    char cellDetail[80];

    scenario = name;
    inputs = quantityScript;
    inputCount = sizeof(quantityScript);
    nextInput = selectionCount = 0;
    gameState = (GameState){ 0 };
    memcpy(gameState.m2026_inventory0Ids, ids, QUANTITY_CELLS);
    memcpy(gameState.m1F90_inventory0Counts, quantities, QUANTITY_CELLS);
    drawFlags = (MenuContext_33C){ 0 };
    itemMenu = (MenuContext_42C){ 0 };
    menu = (MenuContext){ .m330_itemData = &quantityData, .m33C_drawFlags = &drawFlags, .m42C_itemMenu = &itemMenu };

    CHECK(openItemMenu() == 1);
    CHECK(nextInput == inputCount);
    CHECK(selectionCount == QUANTITY_CELLS);
    for (size_t cell = 0; cell < selectionCount; cell++) {
        snprintf(cellDetail, sizeof(cellDetail), "%s, cell %zu", name, cell);
        scenario = cellDetail;
        CHECK(itemMenu.m1184_enabled[cell] == enabled[cell]);
        CHECK(itemMenu.m0_names[cell].m7E_stringWidth == ids[cell]);
        CHECK(itemMenu.m800_counts[cell].m7E_stringWidth == quantities[cell]);
        CHECK(listSelections[cell].frame == cell + 1);
        CHECK(listSelections[cell].cursor == (s32)cell);
        CHECK(listSelections[cell].page == 0);
        CHECK(listSelections[cell].id == (enabled[cell] ? ids[cell] : -1));
        CHECK(listSelections[cell].showSelected == enabled[cell]);
        if (enabled[cell]) {
            CHECK(listSelections[cell].nameTag == ids[cell]);
            CHECK(listSelections[cell].countTag == quantities[cell]);
        }
    }
    for (size_t cell = selectionCount; cell < sizeof(itemMenu.m1184_enabled); cell++) {
        snprintf(cellDetail, sizeof(cellDetail), "%s, cell %zu", name, cell);
        CHECK(itemMenu.m1184_enabled[cell] == 0);
    }
    scenario = name;
    return 0;
}

static int runStatusGauges(const char* name, u8 compare) {
    MenuContext_35C selected = { 0 };
    MenuContext_360 equipment = { .m280_stats = { 20, 40, 30, 10, 10, 10, 80 } };
    MenuContext_330 candidate = { .mB8_computedStats = { 40, 20, 30, 10, 10, 10, 100 } };
    static const s16 baseWidths[2][3] = { { 25, 12, 19 }, { 12, 25, 19 } };
    static const s16 compareWidths[] = { 12, 12, 0 };
    static const s16 compareLeft[] = { 12, 13, 19 };
    static const u8 compareLengths[] = { 3, 3, 0, 0, 0, 0 };
    char rowDetail[80];

    menu = (MenuContext){ .m308_oddOrEven = 1, .m330_itemData = &candidate,
                          .m35C_selectedStats = &selected, .m360_equipment = &equipment };
    selected.m32C0_EB0Length[6] = 7;
    selected.m32CE_1770Length[6] = 8;
    setupStatusMenuForCharacter3Sub2Sub1(0, 160, 112, compare, 1);
    menu = (MenuContext){ 0 };

    /* The hidden candidate value of 100 still sets the scale for both modes. */
    for (size_t row = 0; row < 6; row++) {
        snprintf(rowDetail, sizeof(rowDetail), "%s, row %zu", name, row);
        scenario = rowDetail;
        CHECK(selected.m32EA_rowEnabled[row] == 1);
        CHECK(selected.m32CE_1770Length[row] == (compare ? compareLengths[row] : 0));
        if (row < 3) {
            const SVECTOR* base = selected.m3100_gaugeVertex[row];
            CHECK(base[1].vx - base[0].vx == baseWidths[compare][row]);
        }
        const SVECTOR* delta = selected.m31E0_gaugeVertex[row];
        if (compare && row < 3) {
            CHECK(delta[0].vx == compareLeft[row]);
            CHECK(delta[1].vx - delta[0].vx == compareWidths[row]);
        }
        if (!compare) {
            for (size_t vertex = 0; vertex < 4; vertex++) {
                CHECK(delta[vertex].vx == 0 && delta[vertex].vy == 0 && delta[vertex].vz == 0);
            }
        }
    }
    scenario = name;
    CHECK(selected.m32EA_rowEnabled[6] == 0);
    CHECK(selected.m32C0_EB0Length[6] == 7);
    CHECK(selected.m32CE_1770Length[6] == 8);
    CHECK(selected.m32F2_drawSecondGauge == compare);
    return 0;
}

static int checkStatusEquipNames(const struct EquipCalls* trace, const MenuContext_360* equipment,
                                 u8 isGear, u8 mode, const u8 ids[5]) {
    static const RECT uploads[] = {
        { 0 }, { 320, 39, 40, 13 }, { 352, 39, 40, 13 }, { 352, 39, 40, 13 }, { 320, 52, 40, 13 },
    };
    const u8* weapon = isGear ? gearWeaponName : weaponName;
    const u8* accessory = isGear ? gearAccessoryName : accessoryName;
    int renders = isGear && mode == 0 ? 5 : 4;
    size_t next = 0;

    CHECK(trace->allocations == 1);
    CHECK(equipment->m294_nameEnabled[4] == (mode == 0));
    if (!isGear && mode == 0) {
        CHECK(equipment->m0_names[4].m7E_stringWidth == 96); /* Already rendered on the gear card. */
    }
    for (int row = 0; row < renders; row++) {
        const struct EquipCall* render = &trace->calls[next++];
        int useWeapon = mode == 2 || row == 0 || (isGear && mode == 0 && row == 1);
        if (render->kind == EQUIP_UPLOAD) {
            fprintf(stderr, "%s: unexpected upload at (%d, %d) before rendering row %d\n",
                    scenario, render->rect.x, render->rect.y, row);
        }
        CHECK(render->kind == EQUIP_RENDER && render->image == trace->image);
        CHECK(render->name == (useWeapon ? weapon : accessory));
        CHECK(render->id == ids[row] && render->half == row % 2);
        CHECK(equipment->m294_nameEnabled[row] == 1);
        CHECK(equipment->m0_names[row].m7E_stringWidth == ids[row]);

        /* Gear also uploads row 2 with the flag carried over from row 1. */
        if (row == 1 || row == 3 || (isGear && (row == 2 || row == 4))) {
            const struct EquipCall* upload = &trace->calls[next++];
            const struct EquipCall* sync = &trace->calls[next++];
            CHECK(upload->kind == EQUIP_UPLOAD && upload->image == trace->image);
            CHECK(upload->rect.x == uploads[row].x && upload->rect.y == uploads[row].y);
            CHECK(upload->rect.w == uploads[row].w && upload->rect.h == uploads[row].h);
            CHECK(sync->kind == EQUIP_SYNC && sync->syncMode == 0);
        }
    }
    CHECK(trace->count == next + 1);
    CHECK(trace->calls[next].kind == EQUIP_FREE && trace->calls[next].image == trace->image);
    return 0;
}

static int runStatusEquipNames(void) {
    enum { GEAR_ID = 7 };
    static const struct {
        u8 isGear, mode;
        u8 live[5], backup[5];
    } cases[] = {
        { 0, 0, { 11, 31, 32, 33 },     { 71, 91, 92, 93 } },
        { 0, 1, { 11, 31, 32, 33 },     { 71, 91, 92, 93 } },
        { 0, 2, { 21, 22, 23, 24 },     { 81, 82, 83, 84 } },
        { 1, 0, { 41, 44, 61, 62, 63 }, { 71, 74, 91, 92, 93 } },
        { 1, 1, { 41, 61, 62, 63 },     { 71, 91, 92, 93 } },
        { 1, 2, { 51, 52, 53, 54 },     { 81, 82, 83, 84 } },
    };
    char detail[80];

    inputs = NULL;
    gameState = (GameState){ 0 };
    gameState.m26C_party[TARGET_ID] = (GameStateCharacter){
        .m6A_weaponModifier = { 11, 12, 13, 14 }, .m6F_equipment = { 21, 22, 23, 24 },
        .m74_accessorySlots = { 31, 32, 33 }, .mA0_gearNum = GEAR_ID,
    };
    gameState.m978_gears[GEAR_ID] = (GameStateGear){
        .mC_weapon = { 41, 42, 43, 44 }, .m4_slotItem = { 51, 52, 53, 54 }, .m9_accessorySlots = { 61, 62, 63 },
    };
    drawFlags = (MenuContext_33C){ .m30_partyMemberId = { [TARGET_SLOT] = TARGET_ID } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        u8 isGear = cases[i].isGear, mode = cases[i].mode;
        for (u8 compare = 0; compare < 2; compare++) {
            struct EquipCalls trace = { 0 };
            MenuContext_360 equipment = {
                .m294_nameEnabled = { [4] = mode != 0 }, /* Require both setting and clearing the fifth flag. */
                .m29C_backup6A = { 71, 72, 73, 74 }, .m2A1_backup6F = { 81, 82, 83, 84 },
                .m2A6_backup74 = { 91, 92, 93 },
            };
            snprintf(detail, sizeof(detail), "%s equipment names, mode %d, compare %d",
                     isGear ? "Gear" : "Character", mode, compare);
            scenario = detail;
            menu = (MenuContext){ .m33C_drawFlags = &drawFlags, .m360_equipment = &equipment };
            equipCalls = &trace;
            __real_setupStatusScreenEquipNames(TARGET_SLOT, mode, compare, isGear);
            equipCalls = NULL;
            menu = (MenuContext){ 0 };

            int failed = checkStatusEquipNames(&trace, &equipment, isGear, mode,
                                               compare ? cases[i].backup : cases[i].live);
            free(trace.image);
            if (failed) return 1;
        }
    }
    scenario = "Status equipment names";
    return 0;
}

int main(void) {
    /* The last idle frame is cleanup. Exhaustion draws one extra loop frame. */
    static const u8 cancel[] = { DOWN, CANCEL, IDLE };
    static const u8 confirm[] = { DOWN, CONFIRM, IDLE, IDLE };
    static const u8 fullHP[] = { DOWN, CONFIRM, CANCEL, IDLE };

    if (runPicker("wounded recipient cancel", cancel, sizeof(cancel), WOUNDED_HP, WOUNDED_HP, 0, ITEM_ID, 1) ||
        runPicker("last item confirm", confirm, sizeof(confirm), WOUNDED_HP, 90, 1u << TARGET_SLOT, 0, 0) ||
        /* Items not used up: the last one heals and stays, so the list waits for Cancel. */
        (keepItems = 1, runPicker("last item confirm, Items not used up", fullHP, sizeof(fullHP), WOUNDED_HP, 90, 0,
                                  ITEM_ID, 1)) || (keepItems = 0) ||
        runPicker("full HP confirm then cancel", fullHP, sizeof(fullHP), MAX_HP, MAX_HP, 0, ITEM_ID, 1) ||
        runPartyHeal("party heal, both wounded", CONTROL_HP, 120) ||
        runPartyHeal("party heal, first member full", MAX_HP, MAX_HP) ||
        runMenuBoxInit() || runMenuBoxOpening() ||
        runNameLabelPalettes() || runNameLabelRects() || runSkillsLifecycle() ||
        runSkillsSwitch() || runSkillsLoop() || runSkillsThreshold() || runSkillsPercent() || runSkillsProgress() ||
        runSkillsSparseGlyphs() || runSkillsCoach() || runGoldDigits() || runItemList() || runItemListBackward() ||
        runItemListPageJumps() || runItemListSwap() || runItemListSwapCancel() ||
        runItemSort(6) || runItemSort(7) || runItemHint() ||
        runItemQuantities("Item quantities in adjacent cells", (const u8[]){ 29, 20, 0 },
                          (const u8[]){ 7, 42, 0 }, (const u8[]){ 1, 1, 0 }) ||
        runItemQuantities("Item quantities across a hole", (const u8[]){ 29, 0, 20 },
                          (const u8[]){ 7, 0, 42 }, (const u8[]){ 1, 0, 1 }) ||
        runStatusSwitch() || runStatusCaps() || runStatusGauges("Status compare gauges", 1) ||
        runStatusGauges("Status base gauges", 0) || runStatusEquipNames()) {
        return 1;
    }
    printf("menu item picker: %d checks passed\n", checks);
    return 0;
}
