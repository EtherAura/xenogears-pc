#include "menu/menu.h"

static int checks;
static int failures;
#include "test/check.h"

enum {
    ROW = 1,
    MENU_SELECTION = 2,
    SUBMENU_SELECTION = 1,
    CONFIG = ROW + MENU_SELECTION,
    CONFIG_STRIDE = 8,
    FIRST_LEFT = 0x20,
    FIRST_RIGHT = 0x40,
    SECOND_LEFT = 0x60,
    SECOND_RIGHT = 0x80,
    SENTINEL = 0xFFFF,
    STAGING_GLYPHS = 14,
    STAGING_DRAWS = 8,
    REDRAW_GLYPHS = 4,
};

u32 saveGameMainMenuConfig3[88] = {
    [(CONFIG - 1) * CONFIG_STRIDE] = 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18,
    [CONFIG * CONFIG_STRIDE] = FIRST_LEFT, FIRST_RIGHT, SECOND_LEFT, SECOND_RIGHT,
    SENTINEL, SENTINEL, SENTINEL, SENTINEL,
    [(CONFIG + 1) * CONFIG_STRIDE] = 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98,
};

static MenuContext_354 submenu;
static MenuContext_33C draw_flags;
static MenuContext menu = {
    .m308_oddOrEven = 1,
    .m336_menuSelectedEntry = MENU_SELECTION,
    .m33C_drawFlags = &draw_flags,
    .m354_subMenu = &submenu,
};
MenuContext* gMenuContext = &menu;

typedef struct {
    s32 glyph;
    void* destination;
} GlyphPlacement;

static struct {
    GlyphPlacement placement;
    s32 parity;
} glyph_calls[STAGING_GLYPHS];
static unsigned glyph_count;

static unsigned draw_count;
static unsigned glyph_count_at_draw[STAGING_DRAWS];
static struct {
    unsigned calls;
    s32 index;
    u8 draw;
} cursor;

s32 setupStringInPolyFT4(struct Font* font, s32 glyph, void* polys,
                        s32 oddOrEven, s16 x, s16 y, u16 scale) {
    unsigned call = glyph_count++;
    (void)font;
    (void)x;
    (void)y;
    (void)scale;

    EXPECTF(glyph != SENTINEL, "glyph call %u received a sentinel", call + 1);
    if (call >= STAGING_GLYPHS) {
        return 0;
    }
    glyph_calls[call].placement = (GlyphPlacement){ glyph, polys };
    glyph_calls[call].parity = oddOrEven;
    return call + 1;
}

void menuDraw(void) {
    unsigned call = draw_count++;
    if (call < STAGING_DRAWS) {
        glyph_count_at_draw[call] = glyph_count;
    }
}

void updateCursorPolysLocation(s32 idx, u8 draw) {
    cursor.calls++;
    cursor.index = idx;
    cursor.draw = draw;
}

static void check_glyphs(const GlyphPlacement* expected, unsigned count) {
    EXPECTF(glyph_count == count, "glyph call count was %u, expected %u", glyph_count, count);
    for (unsigned i = 0; i < count && i < glyph_count; i++) {
        EXPECTF(glyph_calls[i].placement.glyph == expected[i].glyph,
                "glyph call %u used %#x, expected %#x", i + 1,
                (unsigned)glyph_calls[i].placement.glyph, (unsigned)expected[i].glyph);
        EXPECTF(glyph_calls[i].placement.destination == expected[i].destination,
                "glyph call %u polygon destination", i + 1);
        EXPECTF(glyph_calls[i].parity == menu.m308_oddOrEven, "glyph call %u parity", i + 1);
    }
}

static void check_columns(s32 left_length, s32 right_length) {
    EXPECTF(submenu.m1400_0Length == left_length, "first column length was %d", submenu.m1400_0Length);
    EXPECTF(submenu.m1404_500Length == right_length, "second column length was %d", submenu.m1404_500Length);
    EXPECTF(submenu.m1408_0OddOrEven == menu.m308_oddOrEven, "first column parity");
    EXPECTF(submenu.m1409_500OddOrEven == menu.m308_oddOrEven, "second column parity");
}

static void test_staging(void) {
    static const GlyphPlacement expected[STAGING_GLYPHS] = {
        /* One pair, then two pairs. Each pass builds a column at a time. */
        { FIRST_LEFT, &submenu.m0_polys[0] },
        { FIRST_RIGHT, &submenu.m500_polys[0] },
        { FIRST_LEFT, &submenu.m0_polys[0] },
        { SECOND_LEFT, &submenu.m0_polys[3] },
        { FIRST_RIGHT, &submenu.m500_polys[0] },
        { SECOND_RIGHT, &submenu.m500_polys[5] },
        /* The sentinel passes still rebuild the prefix and suppress draws. */
        { FIRST_LEFT, &submenu.m0_polys[0] },
        { SECOND_LEFT, &submenu.m0_polys[7] },
        { FIRST_RIGHT, &submenu.m500_polys[0] },
        { SECOND_RIGHT, &submenu.m500_polys[9] },
        { FIRST_LEFT, &submenu.m0_polys[0] },
        { SECOND_LEFT, &submenu.m0_polys[11] },
        { FIRST_RIGHT, &submenu.m500_polys[0] },
        { SECOND_RIGHT, &submenu.m500_polys[13] },
    };
    static const unsigned expected_draws[STAGING_DRAWS] = { 1, 1, 2, 2, 4, 4, 6, 6 };

    processLoadSaveMenuSub3(ROW);

    check_glyphs(expected, STAGING_GLYPHS);
    EXPECTF(draw_count == STAGING_DRAWS, "staging draw count was %u", draw_count);
    for (unsigned i = 0; i < STAGING_DRAWS; i++) {
        EXPECTF(glyph_count_at_draw[i] == expected_draws[i],
                "draw %u followed %u glyph calls, expected %u",
                i + 1, glyph_count_at_draw[i], expected_draws[i]);
    }
    EXPECTF(menu.m33A_numMenuEntries == 2, "valid entry count was %u", (unsigned)menu.m33A_numMenuEntries);
    EXPECTF(draw_flags.mA_354Enabled == 1, "submenu draw flag");
    EXPECTF(cursor.calls == 0, "staging cursor call count was %u", cursor.calls);
    check_columns(11 + 12, 13 + 14);
}

static void test_redraw(void) {
    static const GlyphPlacement expected[REDRAW_GLYPHS] = {
        { FIRST_LEFT, &submenu.m0_polys[0] },
        { FIRST_RIGHT, &submenu.m500_polys[0] },
        { SECOND_LEFT + 0xD, &submenu.m0_polys[1] },
        { SECOND_RIGHT, &submenu.m500_polys[2] },
    };
    glyph_count = 0;
    draw_count = 0;
    cursor.calls = 0;
    submenu.m1408_0OddOrEven = 0;
    submenu.m1409_500OddOrEven = 0;
    draw_flags.m4_drawCursor = 0;
    menu.m338_currentSelectedSubMenuEntry = SUBMENU_SELECTION;

    processLoadSaveMenuSub8(ROW);

    check_glyphs(expected, REDRAW_GLYPHS);
    check_columns(1 + 3, 2 + 4);
    EXPECTF(draw_count == 0, "redraw menuDraw call count was %u", draw_count);
    EXPECTF(cursor.calls == 1, "redraw cursor call count was %u", cursor.calls);
    EXPECTF(cursor.index == SUBMENU_SELECTION + 7, "cursor index was %d", cursor.index);
    EXPECTF(cursor.draw == 1, "cursor request draw flag");
    EXPECTF(draw_flags.m4_drawCursor == 1, "menu cursor draw flag");
}

int main(void) {
    test_staging();
    test_redraw();
    printf("save submenu glyph staging and redraw: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
