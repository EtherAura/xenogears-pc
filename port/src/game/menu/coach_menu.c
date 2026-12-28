/* Deathblow practice on the Skills page. Keep the game's labels, values
 * and flags intact so a page without coach entries draws as usual. */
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
    if (!pcGameplayDeathblowCoach()) return;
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
    }
}

static s32 buildEntry(s32 i, const CoachEntry* entry, s32 buffer) {
    static const u8 lv[] = { 0x15, 0x1F, 0 };
    const u8* symbols = entry->combo == LEVEL ? lv : pcCoachString(entry->combo);
    s32 x = 0xD4, y = 0x1F + i * 13;
    s32 count = 0, divisor;

    /* One quad per glyph in either font. Even four buttons and three
     * digits fit in the row. */
    while (*symbols) {
        setupStringInPolyFT4(gMenuContext->m2DC_font, *symbols++, coachPolys[i][count++], buffer, x, y, 0x1000);
        x += 12;
    }
    x += 4;
    for (divisor = 100; divisor; divisor /= 10) {
        if (entry->number >= divisor) {
            s32 digit = entry->number / divisor % 10;
            setupStringInPolyFT4(gMenuContext->m2DC_font, digit, coachPolys[i][count++], buffer, x, y, 0x1000);
            x += 8;
        }
    }
    return count;
}

u32 pcCoachSkillDraw(void) {
    u32 mask = 0;
    u32 turn = ((u32)g_playTimeInVsync - coachStart) / 90;
    s32 buffer = gMenuContext->m308_oddOrEven;
    s32 i;
    if (!pcGameplayDeathblowCoach()) return 0;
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
        mask |= 1u << i;
    }
    return mask;
}
