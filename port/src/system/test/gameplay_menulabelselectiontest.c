#include <string.h>

#include "menu/menu.h"

static MenuContext menu;
MenuContext* gMenuContext = &menu;

static int checks;
static int failures;
#include "test/check.h"

/* Distinct entries expose substitutions of selection, base, and zero. */
s32 cursorPosXTable[11] = { 10, 20, 30, 40, 90 };
s32 cursorPosYTable[11] = { 45, 55, 65, 75, 100 };
s32 itemTargetLabelX[] = { 130, 140, 150, 160, 170 };
s32 itemTargetLabelY[] = { 25, 35, 45, 55, 65 };
s32 etherListLabelX[] = { 30, 40, 50, 60, 70, 80, 90, 100,
                         110, 120, 180, 190, 200 };
s32 etherListLabelY[] = { 26, 36, 46, 56, 66 };
s32 D_801E9F30[] = { 27, 37, 47, 57, 67 };
s32 gearMenuLabelX[] = { 135, 145, 155, 165, 175 };
s32 gearMenuLabelY[] = { 28, 38, 48, 58, 68 };

static struct {
    unsigned calls;
    SVECTOR* vertices;
    u16 x, y, width, height;
} vertex_call;

void initMemoryCardPolyVerts(SVECTOR* vertices, u16 x, u16 y, u16 width, u16 height) {
    vertex_call.calls++;
    vertex_call.vertices = vertices;
    vertex_call.x = x;
    vertex_call.y = y;
    vertex_call.width = width;
    vertex_call.height = height;
}

typedef struct {
    u8 mode, selection;
    s16 x, y, width, height;
} Placement;

static void test_placement(const Placement* placement, u8 parity) {
    enum { ACTIVE_COUNT = 3, BASE = 2 };
    MenuContext_4E0 labels[ACTIVE_COUNT] = { 0 };
    POLY_FT4 expected[ACTIVE_COUNT][2];
    s32 x_offsets[] = { 4, -3, 7 };
    const u8 initial_flags[] = { 0x80, 0x12, 0x24, 0x48, 0x40 };
    u8 flags[sizeof(initial_flags)];
    u8 mode = placement->mode;
    u8 selection = placement->selection;
    int direct = mode == 0 || mode == 4;

    memcpy(flags, initial_flags, sizeof(flags));
    menu.m308_oddOrEven = parity;
    vertex_call.calls = 0;
    for (int i = 0; i < ACTIVE_COUNT; i++) {
        labels[i].m7E_stringWidth = 29 + i * 6;
        labels[i].m7D_oddOrEven = 1 - parity;
        memset(&labels[i].m0_polys[0], 0x31 + i, sizeof(POLY_FT4));
        memset(&labels[i].m0_polys[1], 0x51 + i, sizeof(POLY_FT4));
        memcpy(expected[i], labels[i].m0_polys, sizeof(expected[i]));
    }
    if (direct) {
        POLY_FT4* poly = &expected[selection][parity];
        poly->x0 = poly->x2 = placement->x;
        poly->y0 = poly->y1 = placement->y;
        poly->x1 = poly->x3 = placement->x + placement->width;
        poly->y2 = poly->y3 = placement->y + placement->height;
    }

    updateMenuSelection2(ACTIVE_COUNT, labels, NULL, x_offsets, &flags[1],
                         selection, BASE, mode);

    EXPECTF(vertex_call.calls == (direct ? 0u : 1u),
            "mode %u parity %u vertex call count", mode, parity);
    if (!direct) {
        EXPECTF(vertex_call.vertices == labels[selection].m50_vertex,
                "mode %u parity %u vertex destination", mode, parity);
        EXPECTF(vertex_call.x == placement->x && vertex_call.y == placement->y,
                "mode %u parity %u vertex origin was (%u, %u)", mode, parity,
                vertex_call.x, vertex_call.y);
        EXPECTF(vertex_call.width == placement->width && vertex_call.height == placement->height,
                "mode %u parity %u vertex size was %u by %u", mode, parity,
                vertex_call.width, vertex_call.height);
    }
    for (int i = 0; i < ACTIVE_COUNT; i++) {
        EXPECTF(labels[i].m7D_oddOrEven == (i == selection ? parity : 1 - parity),
                "mode %u parity %u label %d recorded parity", mode, parity, i);
        for (int buffer = 0; buffer < 2; buffer++) {
            EXPECTF(memcmp(&labels[i].m0_polys[buffer], &expected[i][buffer], sizeof(POLY_FT4)) == 0,
                    "mode %u parity %u label %d polygon buffer %d", mode, parity, i, buffer);
        }
        u8 expected_flag = i == selection ? 1 : (mode == 0 ? 0 : initial_flags[i + 1]);
        EXPECTF(flags[i + 1] == expected_flag,
                "mode %u parity %u label %d flag was %#x", mode, parity, i, flags[i + 1]);
    }
    EXPECTF(flags[0] == initial_flags[0] && flags[ACTIVE_COUNT + 1] == initial_flags[ACTIVE_COUNT + 1],
            "mode %u parity %u flags outside the active span", mode, parity);
}

int main(void) {
    static const Placement placements[] = {
        { 0, 1,  59, 41, 35, 13 }, /* Cursor slot base + selection, with label offsets. */
        { 1, 1, 140, 25, 35, 13 }, /* Item X[selection], Y[0]. */
        { 2, 1,  40, 46, 35, 13 }, /* Ether X[selection], Y[base]. */
        { 3, 1,  24, 47, 35, 13 }, /* Fixed X, menu Y[base]. */
        { 4, 0,  76, 18, 29, 13 }, /* Fixed skill heading, first label width. */
        { 5, 1, 120, 46, 35, 13 }, /* Ether X[8 + selection], Y[base]. */
        { 6, 1, 145, 38, 35, 13 }, /* Gear X and Y both use selection. */
    };
    for (u8 parity = 0; parity < 2; parity++) {
        for (size_t i = 0; i < sizeof(placements) / sizeof(placements[0]); i++) {
            test_placement(&placements[i], parity);
        }
    }
    printf("menu label selection: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
