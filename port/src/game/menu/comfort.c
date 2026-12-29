/* Square on the Item page moves the same pairs of bytes as swapInventorySlots.
 * On the Equipment page it picks the strongest weapon; runEquipMenu swaps it in.
 * Both pages say so, in the running release's language like the rest of the page. */
#include "pc_comfort.h"
#include "main/dialog.h"
#include "main/game_state.h"
#include "main/memory.h"
#include "menu/menu.h"
#include "pc_gameplay.h"
#include "pc_gametext.h"
#include "pc_pad.h"
#include "pc_retail_heap.h"

enum { GUN_MEMBER = 4 }; /* Billy carries guns and their ammunition */

u32 menu2CheckBitmask32(u32 mask, u8 bit); /* m_801C65F4.c */
void transformAndAddPrim(s32 count, SVECTOR* verts, POLY_FT4* polys, s32 oddOrEven); /* m_801C8D78.c */

s32 pcComfortItemsByKind(const u8* ids, s32 slots) {
    s32 i;
    for (i = 1; i < slots; i++) {
        if (ids[i] && (!ids[i - 1] || ids[i] < ids[i - 1])) return 0;
    }
    return 1;
}

void pcComfortSortSlots(u8* ids, u8* counts, s32 slots, const u8 rank[256]) {
    s32 i, j;
    for (i = 1; i < slots; i++) {
        u8 id = ids[i], count = counts[i];
        if (!id) continue;
        for (j = i; j > 0; j--) {
            u8 prev = ids[j - 1];
            if (prev && (rank[prev] < rank[id] || (rank[prev] == rank[id] && prev <= id))) break;
            ids[j] = prev;
            counts[j] = counts[j - 1];
        }
        ids[j] = id;
        counts[j] = count;
    }
}

s32 pcComfortSortItems(void) {
    u8* ids = gameState.m2026_inventory0Ids;
    s32 slots = sizeof(gameState.m2026_inventory0Ids);
    u8 rank[256] = {0}; /* All ranks equal gives the disc's kind order by item number. */

    /* The list itself decides the next order, including after a load or a manual move. */
    if (pcComfortItemsByKind(ids, slots)) {
        const u8* names[256] = {0};
        s32 i, other;
        if (!ids[0]) return 0;
        /* Rank each distinct id by the number of names that precede it. */
        for (i = 0; i < slots && ids[i]; i++) {
            u8 id = ids[i];
            if (names[id]) continue;
            names[id] = getUsableItemName(id);
            for (other = 1; other < id; other++) {
                s32 order;
                if (!names[other]) continue;
                order = pcGameTextCompare(names[id], names[other]);
                if (order > 0) rank[id]++;
                if (order < 0) rank[other]++;
            }
        }
    }
    pcComfortSortSlots(ids, gameState.m1F90_inventory0Counts, slots, rank);
    return 1;
}

u8 pcComfortStrongest(const u8* ids, const u8* counts, const u8* powers, const u8* allowed, s32 slots,
                      u8 inUse, u8 inUsePower) {
    u8 best = 0;
    u8 bestPower = inUse ? inUsePower : 0;
    s32 i;
    if (inUse) {
        for (i = 0; i < slots; i++) {
            if (ids[i] == inUse) {
                if (counts[i] >= 99) return 0;
                break;
            }
        }
    }
    for (i = 0; i < slots; i++) {
        if (!ids[i] || !counts[i] || !allowed[i]) continue;
        if (powers[i] > bestPower || (best && powers[i] == bestPower && ids[i] < best)) {
            best = ids[i];
            bestPower = powers[i];
        }
    }
    return best;
}

/* The weapon rows buildEquipCandidateList (m_801DE29C.c) lists for the first row of the page. */
u8 pcComfortStrongestWeapon(u8 slot, u8 isGear) {
    enum { ROWS = sizeof(gameState.m1D9C_inventory1Ids), FIRST_AMMO = 50, WEAPON_TYPES = 5 };
    const MenuContext_330* data = gMenuContext->m330_itemData;
    u8 member = gMenuContext->m33C_drawFlags->m30_partyMemberId[slot];
    const u8* ids = isGear ? gameState.m2120_inventory3Ids : gameState.m1D9C_inventory1Ids;
    const u8* counts = isGear ? gameState.m20BC_inventory3Counts : gameState.m1D38_inventory1Counts;
    u8 powers[ROWS] = {0}, allowed[ROWS] = {0};
    u8 gear, inUse, inUsePower;
    s32 i;

    if (member == GUN_MEMBER) return 0;
    gear = gameState.m26C_party[member].mA0_gearNum;
    for (i = 0; i < ROWS; i++) {
        u8 id = ids[i];
        if (id >= FIRST_AMMO) continue;
        if (isGear) {
            const MenuGearWeapon* weapon = &data->m18_gearWeapons[id];
            powers[i] = weapon->mE_power;
            allowed[i] = menu2CheckBitmask32(weapon->m4_gearMask, gear) != 0 && weapon->mF_slotType < WEAPON_TYPES;
        } else {
            const MenuWeaponStats* weapon = &data->m0_weaponStats[id];
            powers[i] = weapon->mC_power;
            allowed[i] = menu2CheckBitmask(weapon->m0_equipMask, member) != 0 && weapon->m6_slotType[0] < WEAPON_TYPES;
        }
    }
    if (isGear) {
        inUse = gameState.m978_gears[gear].mC_weapon[0];
        inUsePower = data->m18_gearWeapons[inUse].mE_power;
    } else {
        inUse = gameState.m26C_party[member].m6A_weaponModifier[0];
        inUsePower = data->m0_weaponStats[inUse].mC_power;
    }
    return pcComfortStrongest(ids, counts, powers, allowed, ROWS, inUse, inUsePower);
}

/* The hint: the menu font's picture of the button, which shows the player's own controller or key as on the
 * Skills page, and the page's letters. In the menu module's BSS with the pages; an older state has no hint
 * until the page next sets one up. */
static u8 hintPage; /* PC_COMFORT_*, 0 for none */
static u8 hintReady; /* 1 once the page's hint text and quads have been prepared */
static u8 hintLines;
static u8 hintShade; /* last setItemMenuShadeMode mode while the Item page is open */
static s16 hintButtonX, hintButtonY;
static u16 hintButtonGlyph[2];
static MenuContext_4E0 hintText[2];
static POLY_FT4 hintButton[2]; /* a quad for each buffer */
static SVECTOR hintButtonVertex[4];

static s32 squarePicture(void) {
    enum {
        SQUARE = 3,
#if VERSION_JP
        SQUARE_PICTURE = 0xFA, TRIANGLE_PICTURE = 0xFB, /* the order of the attacks: weak, middle */
#else
        TRIANGLE_PICTURE = 0xFA, SQUARE_PICTURE = 0xFB,
#endif
    };
    /* With the other release's controls each picture stands for its partner's button. */
    return pcPadPromptSlot(SQUARE) == SQUARE ? SQUARE_PICTURE : TRIANGLE_PICTURE;
}

static void hintButtonAt(s32 x, s32 y) {
    s32 picture = squarePicture();
    s32 i;
    hintButtonX = x;
    hintButtonY = y;
    for (i = 0; i < 2; i++) {
        setupStringInPolyFT4(gMenuContext->m2DC_font, picture, hintButton, i, x, y, 0x1000);
        hintButtonGlyph[i] = picture;
    }
    initMemoryCardPolyVerts(hintButtonVertex, x, y, hintButton[0].x1 - hintButton[0].x0,
                            hintButton[0].y2 - hintButton[0].y0);
}

void pcComfortItemHint(u16* image) {
    /* V=0x5B sits below the item description (0x4E..0x5A) so turning Comfort buttons on with
     * the page open uploads the label without overwriting the selected item's description. */
    enum { RIGHT = 0x130, Y = 0xA1, UNITS = 0x39, STRIDE = 0x3C, ROWS = 0xD, BYTES = 0x618, V = 0x5B };
#if VERSION_JP
    static const u8 text[] = { 0xFB, 0x70, 0xFD, 0xC1, 0 }; /* 整理 */
#else
    static const u8 text[] = { 0x32, 0x4B, 0x4E, 0x50, 0 }; /* Sort */
#endif
    u16* own;
    RECT rect = { 0x140, V, STRIDE, ROWS };
    s32 i, width, x;

    (void)image;
    hintPage = PC_COMFORT_ITEM;
    hintReady = 0;
    if (!pcGameplayMenuComfort()) return;
    own = allocateHeap(PC_HEAP_BYTES(BYTES), 0);
    bzero(own, BYTES);
    width = hintText[0].m7E_stringWidth = renderString((u8*)text, own, UNITS, 1);
    LoadImage(&rect, own);
    DrawSync(0);
    freeHeap(own);
    x = RIGHT - width;
    initMenuContext_1DE0(&hintText[0], 1, 0, 0);
    for (i = 0; i < 2; i++) setupMenuPolyFT4(&hintText[0].m0_polys[i], x, Y, 0, V, width, ROWS);
    initMemoryCardPolyVerts(hintText[0].m50_vertex, x, Y, width, ROWS);
    hintButtonAt(x - 16, Y);
    hintLines = 1;
    hintReady = 1;
    if (hintShade) pcComfortHintShade(hintShade);
}

void pcComfortEquipHint(u8 slot, u8 listMode) {
    enum { X = 0x10, Y = 0x96, FIRST = 8, ROWS = 0xD, BYTES = 0x3F6 }; /* the description's place and images */
#if VERSION_JP
    static const u8 lines[][9] = { { 0xFA, 0x62, 0xF9, 0xA1, 0xFD, 0x0D, 0xF9, 0x5E, 0 } }; /* 最強武器 */
#else
    static const u8 lines[][7] = {
        { 0x21, 0x41, 0x4F, 0x50, 0 }, /* Best */
        { 0x36, 0x41, 0x3D, 0x4C, 0x4B, 0x4A, 0 } /* Weapon */
    };
#endif
    const MenuContext_434* page = gMenuContext->m434_equipMenu;
    s32 count = sizeof(lines) / sizeof(lines[0]);
    s32 described = 0, i;
    u16* image;

    if (page->mA18_drawDescription) {
        for (i = 0; i < 3; i++) described |= page->m880_description[i].m7E_stringWidth;
    }
    if (!pcGameplayMenuComfort() || listMode || described ||
        gMenuContext->m33C_drawFlags->m30_partyMemberId[slot] == GUN_MEMBER) {
        pcComfortHintClear();
        return;
    }
    if (hintPage == PC_COMFORT_EQUIP && hintReady) return;
    image = ALLOC_TEXT_IMAGE(BYTES);
    bzero(image, BYTES);
    for (i = 0; i < count; i++) {
        RECT rect = { ((FIRST + i) & 1) * 24 + 0x180, (FIRST + i) / 2 * ROWS + 0x80, 0x28, ROWS };
        hintText[i].m7E_stringWidth = renderString((u8*)lines[i], image, 0x24, 0);
        LoadImage(&rect, image);
        DrawSync(0);
        initMenuContext_1DE0(&hintText[i], FIRST + i, 0x80, 0x81);
        initMemoryCardPolyVerts(hintText[i].m50_vertex, X + 16, Y + i * 16, hintText[i].m7E_stringWidth, ROWS);
    }
    freeHeap(image);
    hintShade = 0;
    hintButtonAt(X, Y);
    hintLines = count;
    hintPage = PC_COMFORT_EQUIP;
    hintReady = 1;
}

void pcComfortHintClear(void) {
    hintPage = 0;
    hintReady = 0;
}

void pcComfortHintShade(u8 mode) {
    s32 i;
    hintShade = mode;
    if (hintPage != PC_COMFORT_ITEM || !hintReady) return;
    for (i = 0; i < 2; i++) {
        setMenuPolyShadeMode(&hintText[0].m0_polys[i], mode);
        setMenuPolyShadeMode(&hintButton[i], mode);
    }
}

void pcComfortHintDraw(s32 page) {
    s32 buffer = gMenuContext->m308_oddOrEven;
    s32 i, picture;
    if (!pcGameplayMenuComfort()) return;
    if (page == PC_COMFORT_ITEM &&
        ((hintPage == PC_COMFORT_ITEM && !hintReady) || (!hintPage && gMenuContext->m33C_drawFlags->m48_draw42C))) {
        pcComfortItemHint(NULL);
    }
    if (hintPage != page || !hintReady) return;
    picture = squarePicture();
    if (hintButtonGlyph[buffer] != picture) {
        setupStringInPolyFT4(gMenuContext->m2DC_font, picture, hintButton, buffer, hintButtonX, hintButtonY, 0x1000);
        initMemoryCardPolyVerts(hintButtonVertex, hintButtonX, hintButtonY,
                                hintButton[buffer].x1 - hintButton[buffer].x0,
                                hintButton[buffer].y2 - hintButton[buffer].y0);
        if (page == PC_COMFORT_ITEM && hintShade) setMenuPolyShadeMode(&hintButton[buffer], hintShade);
        hintButtonGlyph[buffer] = picture;
    }
    transformAndAddPrim(1, hintButtonVertex, hintButton, buffer);
    for (i = 0; i < hintLines; i++) {
        transformAndAddPrim(1, hintText[i].m50_vertex, hintText[i].m0_polys, buffer);
    }
}
