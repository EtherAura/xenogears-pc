/* Deathblow practice on the Skills page: the buttons and the level a row
 * still needs, where the game has its bar. The percentage stays. Keep the
 * game's labels in use, values and flags intact so a page without coach
 * entries draws as usual. */
#include "main/dialog.h"
#include "main/memory.h"
#include "menu/menu.h"
#include "pc_coach.h"
#include "pc_gameplay.h"

void drawMultiPolys(s32 count, POLY_FT4* polys, s32 oddOrEven);

enum { ROWS = 13, LEVEL = PC_COACH_COUNTERS, QUADS = 8 };

typedef struct {
    u8 combo;
    u16 number;
} CoachEntry;

typedef struct {
    CoachEntry entries[PC_COACH_COUNTERS + 1];
    u8 count;
    u8 shown[2];
    u8 quads[2];
} CoachRow;

/* In the menu module's BSS with the page. In an older state every count
 * is zero until setupSkillMenuPage next runs. */
static CoachRow coachRows[ROWS];
static POLY_FT4 coachPolys[ROWS][QUADS][2];
static u32 coachStart;
static u8 coachHidden; /* the coached row whose name the game still hides, from 1; 0 for none */
static u8 coachSlot; /* the page's slot, from 1: rebuilt when hints turn on or the learning rate changes */
static s16 coachRate; /* pcGameplayDeathblowLearning() the rows were built for, or -1 */

/* Question marks for a name the player has not earned yet, in that row's
 * own label: the game leaves it unused until then. */
static void nameHidden(s32 i) {
    enum { WIDTH = 20, STRIDE = 24, ROWS_H = 0xD, BYTES = STRIDE * ROWS_H * 2 };
    static const u8 text[] = {
#if VERSION_JP
        0x52, 0x52, 0x52, 0x52, 0x52, 0x52, 0
#else
        0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0
#endif
    };
    MenuContext_4E0* name = &gMenuContext->m438_skillMenu->m0_names[i];
    s32 buffer = gMenuContext->m308_oddOrEven;
    s32 y = i * 13 + 0x1F;
    u16* image = ALLOC_TEXT_IMAGE(BYTES);
    POLY_FT4* p = &name->m0_polys[buffer];
    RECT rect;

    bzero(image, BYTES);
    /* 24-word stride and upload width keep an even row's strip out of the next slot at +24. */
    name->m7E_stringWidth = renderString((u8*)text, image, WIDTH, 0);
    rect.x = (i & 1) * STRIDE + 0x180; /* where setupSkillMenuPage puts the row's text */
    rect.y = (i / 2) * ROWS_H + 0x80;
    rect.w = STRIDE;
    rect.h = ROWS_H;
    LoadImage(&rect, image);
    DrawSync(0);
    freeHeap(image);
    initMenuContext_1DE0(name, i, 0x80, 0x81);
    p->x0 = p->x2 = 0x5C;
    p->x1 = p->x3 = 0x5C + name->m7E_stringWidth;
    p->y0 = p->y1 = y;
    p->y2 = p->y3 = y + ROWS_H;
    name->m7D_oddOrEven = buffer;
}

void pcCoachSkillPage(u8 slot) {
    MenuContext_438* page = gMenuContext->m438_skillMenu;
    s32 character = gMenuContext->m33C_drawFlags->m30_partyMemberId[slot];
    const GameStateCharacter* member = &gameState.m26C_party[character];
    const MenuStatTable* table;
    const u8* levels;
    s32 limit = gameState.m22B6_gameFlags & 0x4000 ? ROWS : 7;
    s32 allowHidden = 1;
    s32 i, j;

    for (i = 0; i < ROWS; i++) coachRows[i].count = 0;
    coachHidden = 0;
    coachSlot = slot + 1;
    if (!pcGameplayDeathblowCoach()) {
        coachRate = -1;
        return;
    }
    coachRate = (s16)pcGameplayDeathblowLearning();
    table = &page->m2578_skillRequirements[character];
    /* MenuStatTable names only the requirements. The levels start at
     * byte 0x100 of the same record, as in learnDeathblow. */
    levels = (const u8*)table + 0x100;
    coachStart = g_playTimeInVsync;
    for (i = 0; i < limit; i++) {
        CoachRow* row = &coachRows[i];
        u16 left[PC_COACH_COUNTERS];
        s32 missing;
        if (page->m2596_enabled[i]) {
            if (!page->m25A3_showBar[i]) continue; /* learned */
        } else {
            if (!allowHidden) continue;
            allowHidden = 0; /* at most one unnamed row */
        }

        missing = pcCoachLeft(member->m56_battleCommandLoadout, table->m0_requirements[i],
                              member->m90_deathblowProgress,
                              member->m55_deathblowLearnRate + member->mA1_deathblowLearnBonus, left);
        /* The results screen stops at a level gate or the first skill
         * ready to learn. Keep coaching percentages already in view. */
        if (levels[i] > member->m62_Level || missing == 0) allowHidden = 0;
        if (levels[i] == 0xFF || missing < 0) continue;
        for (j = 0; j < PC_COACH_COUNTERS; j++) {
            if (left[j]) {
                CoachEntry* entry = &row->entries[row->count++];
                entry->combo = j;
                entry->number = left[j] > 999 ? 999 : left[j];
            }
        }
        if (levels[i] > member->m62_Level) {
            CoachEntry* entry = &row->entries[row->count++];
            entry->combo = LEVEL;
            entry->number = levels[i];
        }
        /* Invalidate both copies without touching in-flight polygons. */
        row->quads[0] = row->quads[1] = 0;
        if (row->count && !page->m2596_enabled[i]) {
            nameHidden(i);
            coachHidden = i + 1;
        }
    }
}

static const u8* entrySymbols(const CoachEntry* entry) {
    static const u8 lv[] = { 0x15, 0x1F, 0 };
    return entry->combo == LEVEL ? lv : pcCoachString(entry->combo);
}

/* Left edge of a row's entries. The digits of a percentage below 100 start
 * at 0x112, so a row with a wider entry moves left, into the column where a
 * learned row has its AP. (At 100 only the short level is left to show.) */
static s32 rowLeft(s32 i) {
    enum { LEFT = 0xD4, RIGHT = 0x110 };
    const CoachRow* row = &coachRows[i];
    s32 widest = 0, j;
    if (!gMenuContext->m438_skillMenu->m25A3_showBar[i]) return LEFT;
    for (j = 0; j < row->count; j++) {
        const CoachEntry* entry = &row->entries[j];
        const u8* symbols = entrySymbols(entry);
        s32 width = entry->number >= 100 ? 28 : entry->number >= 10 ? 20 : 12;
        while (*symbols++) width += 12;
        if (width > widest) widest = width;
    }
    return LEFT + widest > RIGHT ? RIGHT - widest : LEFT;
}

static s32 buildEntry(s32 i, const CoachEntry* entry, s32 buffer) {
    enum { TEXT_DOWN = 3 }; /* puts the small letters and digits level with the names */
    const u8* symbols = entrySymbols(entry);
    s32 x = rowLeft(i), y = 0x1F + i * 13;
    s32 count = 0, divisor;

    /* One quad per glyph in either font. */
    while (*symbols) {
        setupStringInPolyFT4(gMenuContext->m2DC_font, *symbols++, coachPolys[i][count++], buffer, x,
                             entry->combo == LEVEL ? y + TEXT_DOWN : y, 0x1000);
        x += 12;
    }
    x += 4;
    for (divisor = 100; divisor; divisor /= 10) {
        if (entry->number >= divisor) {
            s32 digit = entry->number / divisor % 10;
            setupStringInPolyFT4(gMenuContext->m2DC_font, digit, coachPolys[i][count++], buffer, x, y + TEXT_DOWN, 0x1000);
            x += 8;
        }
    }
    return count;
}

u32 pcCoachSkillDraw(void) {
    u32 mask = 0;
    u32 turn;
    s32 buffer = gMenuContext->m308_oddOrEven;
    s32 i;
    if (!pcGameplayDeathblowCoach()) return 0;
    if (coachSlot && coachRate != pcGameplayDeathblowLearning()) pcCoachSkillPage(coachSlot - 1);
    turn = ((u32)g_playTimeInVsync - coachStart) / 90;
    for (i = 0; i < ROWS; i++) {
        CoachRow* row = &coachRows[i];
        u32 index;
        if (!row->count) continue;
        index = turn % row->count;
        /* menuDraw alternates buffers before building the ordering table.
         * Only prepare and link this picture's half of each pair. */
        if (!row->quads[buffer] || row->shown[buffer] != index) {
            row->quads[buffer] = buildEntry(i, &row->entries[index], buffer);
            row->shown[buffer] = index;
        }
        drawMultiPolys(row->quads[buffer], coachPolys[i][0], buffer);
        if (coachHidden == i + 1) {
            MenuContext_4E0* name = &gMenuContext->m438_skillMenu->m0_names[i];
            MENU_TEXT_PRIM(&gMenuContext->m1D4_currentDrawContext->m70_ot[4], &name->m0_polys[name->m7D_oddOrEven]);
        }
        mask |= 1u << i;
    }
    return mask;
}
