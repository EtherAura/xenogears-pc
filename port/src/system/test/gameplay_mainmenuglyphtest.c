#include <string.h>

#include "menu/menu.h"

static int checks;
static int failures;
#include "test/check.h"

static MenuContext menu;
static MenuContext_350 main_menu;
static MenuContext_33C draw_flags;
static u8 font_token;
MenuContext* gMenuContext = &menu;

enum { ROWS = 2, GLYPH_CALLS = ROWS * 2 };

static struct {
    struct Font* font;
    s32 glyph;
    void* destination;
    s32 parity;
    s16 x, y;
    u16 scale;
} glyph_calls[GLYPH_CALLS];
static const s32 polygon_counts[GLYPH_CALLS] = { 1, 3, 2, 4 };
static unsigned glyph_call_count;

static struct {
    unsigned calls;
    s32 selection;
    u8 draw;
} cursor;

s32 setupStringInPolyFT4(struct Font* font, s32 glyph, void* polys,
                        s32 oddOrEven, s16 x, s16 y, u16 scale) {
    unsigned call = glyph_call_count++;
    if (call >= GLYPH_CALLS) {
        return 0;
    }
    glyph_calls[call].font = font;
    glyph_calls[call].glyph = glyph;
    glyph_calls[call].destination = polys;
    glyph_calls[call].parity = oddOrEven;
    glyph_calls[call].x = x;
    glyph_calls[call].y = y;
    glyph_calls[call].scale = scale;
    return polygon_counts[call];
}

void updateCursorPolysLocation(s32 idx, u8 draw) {
    cursor.calls++;
    cursor.selection = idx;
    cursor.draw = draw;
}

static void check_update(u32 config[ROWS][2], u8 selection, u8 parity,
                         const s32 expected_glyphs[GLYPH_CALLS]) {
    void* const expected_destinations[GLYPH_CALLS] = {
        &main_menu.m0_polys[0], &main_menu.m8C0_polys[0],
        &main_menu.m0_polys[1], &main_menu.m8C0_polys[3],
    };
    menu.m308_oddOrEven = parity;
    draw_flags.m4_drawCursor = 0;
    glyph_call_count = 0;
    memset(glyph_calls, 0, sizeof(glyph_calls));
    cursor.calls = 0;
    cursor.selection = -1;
    cursor.draw = 0;

    updateMenuSelection(ROWS, selection, config);

    EXPECTF(glyph_call_count == GLYPH_CALLS, "selection %u glyph call count", selection);
    for (unsigned i = 0; i < GLYPH_CALLS; i++) {
        EXPECTF(glyph_calls[i].font == (void*)&font_token,
                "selection %u call %u font", selection, i);
        EXPECTF(glyph_calls[i].glyph == expected_glyphs[i],
                "selection %u call %u glyph was %#x", selection, i, (unsigned)glyph_calls[i].glyph);
        EXPECTF(glyph_calls[i].destination == expected_destinations[i],
                "selection %u call %u destination", selection, i);
        EXPECTF(glyph_calls[i].parity == parity, "selection %u call %u parity", selection, i);
        EXPECTF(glyph_calls[i].x == 0xA0 && glyph_calls[i].y == 0x96 && glyph_calls[i].scale == 0x1000,
                "selection %u call %u origin and scale", selection, i);
    }
    EXPECTF(main_menu.m1188_numEntries2 == 3, "selection %u first column length", selection);
    EXPECTF(main_menu.m118C_numEntries == 7, "selection %u second column length", selection);
    EXPECTF(main_menu.m1190_0OddOrEven == parity, "selection %u first column parity", selection);
    EXPECTF(main_menu.m1191_8C0OddOrEven == parity, "selection %u second column parity", selection);
    EXPECTF(cursor.calls == 1, "selection %u cursor call count", selection);
    EXPECTF(cursor.selection == selection, "selection %u cursor index was %d", selection, cursor.selection);
    EXPECTF(cursor.draw == 1, "selection %u cursor request draw flag", selection);
    EXPECTF(draw_flags.m4_drawCursor == 1, "selection %u menu cursor draw flag", selection);
}

int main(void) {
    u32 config[ROWS][2] = { { 0x20, 0x40 }, { 0x60, 0x80 } };
    const s32 first_glyphs[GLYPH_CALLS] = { 0x2D, 0x40, 0x60, 0x80 };
    const s32 second_glyphs[GLYPH_CALLS] = { 0x20, 0x40, 0x6D, 0x80 };

    menu.m2DC_font = &font_token;
    menu.m350_mainMenu = &main_menu;
    menu.m33C_drawFlags = &draw_flags;
    memset(main_menu.m0_polys, 0xA5, sizeof(main_menu.m0_polys));
    memset(main_menu.m8C0_polys, 0x5A, sizeof(main_menu.m8C0_polys));
    main_menu.m1188_numEntries2 = 8;
    main_menu.m118C_numEntries = 9;
    main_menu.m1190_0OddOrEven = 1;
    main_menu.m1191_8C0OddOrEven = 1;

    check_update(config, 0, 0, first_glyphs);
    check_update(config, 1, 1, second_glyphs);

    printf("main menu glyph selection: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
