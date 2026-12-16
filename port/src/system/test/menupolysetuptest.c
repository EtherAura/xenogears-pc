#include "menu/menu.h"

static int checks;
static int failures;
#include "test/check.h"

enum { RAW_TEXTURE = 1, SEMITRANS = 2 };

static void test_geometry(void) {
    enum { X = 37, Y = 91, U = 250, V = 245, WIDTH = 13, HEIGHT = 19 };
    POLY_FT4 poly = {
        .r0 = 0x12, .g0 = 0x34, .b0 = 0x56, .code = 0x2F,
        .clut = 0x789A, .tpage = 0x01CB,
    };
    const int right = X + WIDTH;
    const int bottom = Y + HEIGHT;
    const u8 right_u = (u8)(U + WIDTH);
    const u8 bottom_v = (u8)(V + HEIGHT);

    setupMenuPolyFT4(&poly, X, Y, U, V, WIDTH, HEIGHT);

    EXPECT(poly.x0 == X && poly.y0 == Y);
    EXPECT(poly.x1 == right && poly.y1 == Y);
    EXPECT(poly.x2 == X && poly.y2 == bottom);
    EXPECT(poly.x3 == right && poly.y3 == bottom);
    EXPECT(poly.u0 == U && poly.v0 == V);
    EXPECT(poly.u1 == right_u && poly.v1 == V);
    EXPECT(poly.u2 == U && poly.v2 == bottom_v);
    EXPECT(poly.u3 == right_u && poly.v3 == bottom_v);
    EXPECT(poly.r0 == 0x12 && poly.g0 == 0x34 && poly.b0 == 0x56);
    EXPECT(poly.code == 0x2F);
    EXPECT(poly.clut == 0x789A);
    EXPECT(poly.tpage == 0x01CB);
}

static void test_shade_modes(void) {
    enum { BASE_TPAGE = 0x0145, BLEND_BIT = 0x20 };
    static const struct {
        u8 mode;
        u8 initial_semitrans;
        u8 expected_semitrans;
        u8 rgb;
        u16 tpage;
    } cases[] = {
        { 0, SEMITRANS, 0,         0x80, BASE_TPAGE },
        { 1, 0,         SEMITRANS, 0x21, BASE_TPAGE | BLEND_BIT },
        { 2, 0,         0,         0x80, BASE_TPAGE },
        { 2, SEMITRANS, SEMITRANS, 0x80, BASE_TPAGE },
        { 3, 0,         0,         0x21, BASE_TPAGE },
        { 3, SEMITRANS, SEMITRANS, 0x21, BASE_TPAGE },
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        POLY_FT4 poly = { .r0 = 0x17, .g0 = 0x39, .b0 = 0x5B, .tpage = BASE_TPAGE };
        SetPolyFT4(&poly);
        const u8 opcode = poly.code & ~(RAW_TEXTURE | SEMITRANS);
        const u8 initial_code = opcode | RAW_TEXTURE | cases[i].initial_semitrans;
        poly.code = initial_code;

        setMenuPolyShadeMode(&poly, cases[i].mode);

        EXPECTF(poly.code == (opcode | cases[i].expected_semitrans),
                "mode %u, initial code %#x, actual code %#x",
                cases[i].mode, initial_code, poly.code);
        EXPECTF(poly.r0 == cases[i].rgb && poly.g0 == cases[i].rgb && poly.b0 == cases[i].rgb,
                "mode %u, initial code %#x, actual RGB (%#x, %#x, %#x)",
                cases[i].mode, initial_code, poly.r0, poly.g0, poly.b0);
        EXPECTF(poly.tpage == cases[i].tpage,
                "mode %u, initial code %#x, actual tpage %#x",
                cases[i].mode, initial_code, poly.tpage);
    }
}

int main(void) {
    test_geometry();
    test_shade_modes();
    printf("menu polygon setup and shade: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
