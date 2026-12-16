#include <string.h>

#include "menu/menu.h"

static MenuContext menu;
MenuContext* gMenuContext = &menu;

static int checks;
static int failures;
#include "test/check.h"

enum { RAW_TEXTURE = 1, SEMITRANS = 2, ADDITIVE_TPAGE = 0x20 };

static void seed_poly(POLY_FT4* poly, int seed, u8 flags) {
    memset(poly, seed, sizeof(*poly));
    poly->code = 0x2C | flags;
    poly->r0 = seed;
    poly->g0 = seed + 1;
    poly->b0 = seed + 2;
    poly->tpage = 0x140 | seed;
}

static void set_rgb(POLY_FT4* poly, u8 value) {
    poly->r0 = value;
    poly->g0 = value;
    poly->b0 = value;
}

static void test_poly_modes(void) {
    static const u8 colors[] = { 0x80, 0x21, 0x80, 0x21 };
    for (u8 mode = 0; mode <= 4; mode++) {
        for (u8 flags = 0; flags <= (RAW_TEXTURE | SEMITRANS); flags++) {
            POLY_FT4 poly;
            POLY_FT4 expected;
            seed_poly(&poly, 0x12 + mode * 4 + flags, flags);
            memcpy(&expected, &poly, sizeof(expected));

            /* ShadeTex is cleared before dispatch, including for mode 4. */
            expected.code &= ~RAW_TEXTURE;
            if (mode < sizeof(colors)) {
                set_rgb(&expected, colors[mode]);
            }
            if (mode == 0) {
                expected.code &= ~SEMITRANS;
            }
            if (mode == 1) {
                expected.code |= SEMITRANS;
                expected.tpage |= ADDITIVE_TPAGE;
            }

            setMenuPolyShadeMode(&poly, mode);
            EXPECTF(memcmp(&poly, &expected, sizeof(poly)) == 0,
                    "polygon mode %u, initial flags %#x", mode, flags);
        }
    }
}

static void test_box_shade(u8 parity, u8 mode) {
    MenuContext_364 box = { 0 };
    enum { BOX_SLOT = 3 };
    box.m71C_oddOrEven = parity;
    menu.m364_menuBoxes[BOX_SLOT] = &box;

    /* The four edge loops overlap adjacent arrays. The 23 visits cover
       these 15 distinct frame packets in each buffer. */
    POLY_FT4 (*const frame[])[2] = {
        &box.m0_corners[0], &box.m0_corners[1], &box.m0_corners[2], &box.m0_corners[3],
        &box.m140_topEdge[0], &box.m140_topEdge[1],
        &box.m1E0_bottomEdge[0], &box.m1E0_bottomEdge[1],
        &box.m280_leftEdge[0], &box.m280_leftEdge[1],
        &box.m320_rightEdge[0], &box.m320_rightEdge[1],
        &box.m3C0_innerEdge,
        &box.m410_innerCorners[0], &box.m410_innerCorners[1],
    };
    POLY_FT4 expected[sizeof(frame) / sizeof(frame[0])][2];
    POLY_G4 background[2];

    for (size_t i = 0; i < sizeof(frame) / sizeof(frame[0]); i++) {
        for (u8 buffer = 0; buffer < 2; buffer++) {
            u8 flags = RAW_TEXTURE | ((i + buffer) % 2 ? SEMITRANS : 0);
            seed_poly(&(*frame[i])[buffer], 0x40 + i * 2 + buffer, flags);
        }
        memcpy(expected[i], *frame[i], sizeof(expected[i]));
        expected[i][parity].code &= ~RAW_TEXTURE;
        set_rgb(&expected[i][parity], mode ? 0x21 : 0x80);
    }
    memset(&box.m4B0_background[0], 0x61, sizeof(box.m4B0_background[0]));
    memset(&box.m4B0_background[1], 0x72, sizeof(box.m4B0_background[1]));
    memcpy(background, box.m4B0_background, sizeof(background));

    setMenuBoxShadeMode(BOX_SLOT, mode);
    for (size_t i = 0; i < sizeof(frame) / sizeof(frame[0]); i++) {
        for (u8 buffer = 0; buffer < 2; buffer++) {
            EXPECTF(memcmp(&(*frame[i])[buffer], &expected[i][buffer], sizeof(POLY_FT4)) == 0,
                    "box parity %u, mode %u, frame packet %zu, buffer %u", parity, mode, i, buffer);
        }
    }
    EXPECTF(memcmp(box.m4B0_background, background, sizeof(background)) == 0,
            "box parity %u, mode %u, background", parity, mode);
    menu.m364_menuBoxes[BOX_SLOT] = NULL;
}

int main(void) {
    test_poly_modes();
    for (u8 parity = 0; parity < 2; parity++) {
        test_box_shade(parity, 0);
        test_box_shade(parity, 1);
    }
    printf("menu polygon and box shade: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
