/* The CPU rasteriser of the map viewer's exports (maprast.h): untextured lines
 * and quads keep their colour in every pixel, on a very long line too, where
 * the weights add up to a little more than 1. */
#include "maprast.h"

#include <stdio.h>
#include <string.h>

static int checks, failures;
static const char* at; /* the case under test */
#define CHECK_CONTEXT fprintf(stderr, "%s: ", at)
#include "test/check.h"

#define W 320
#define H 216
#define BACKGROUND 0xFF000000u

static uint32_t picture[W * H], covered[W * H];

typedef struct {
    const char* name;
    int16_t x[4], y[4];
    int count; /* 2: a line, 4: a quad */
    uint8_t rgb[3];
    int pixels; /* 0: 100 or more */
    uint32_t colour;
} Case;

#define FAR_LINE {29561, -29439}, {-14408, 14443}, 2
#define FAR_LINE_BACK {-29439, 29561}, {14443, -14408}, 2
#define QUAD {8, 72, 8, 72}, {8, 8, 40, 40}, 4

static const Case cases[] = {
    /* A full colour stays out of the next one's byte. */
    {"far line, full red", FAR_LINE, {255, 80, 60}, 0, 0xFF3C50FFu},
    {"far line, white", FAR_LINE, {255, 255, 255}, 0, 0xFFFFFFFFu},
    {"far line, full blue", FAR_LINE, {0, 0, 255}, 0, 0xFFFF0000u},
    {"far line, ends swapped", FAR_LINE_BACK, {255, 80, 60}, 0, 0xFF3C50FFu},
    {"far line, no full colour", FAR_LINE, {100, 80, 60}, 0, 0xFF3C5064u},
    {"short line", {10, 60}, {10, 40}, 2, {255, 80, 60}, 50, 0xFF3C50FFu},
    {"level line", {-30000, 30000}, {100, 100}, 2, {255, 80, 60}, 320, 0xFF3C50FFu},
    {"flat quad", QUAD, {200, 100, 50}, 2048, 0xFF3264C8u},
};

static XgPrim prim(const Case* c, int r, int g, int b) {
    XgPrim p;
    memset(&p, 0, sizeof(p));
    memcpy(p.x, c->x, sizeof(p.x));
    memcpy(p.y, c->y, sizeof(p.y));
    for (int k = 0; k < 4; k++) {
        p.r[k] = (uint8_t)r, p.g[k] = (uint8_t)g, p.b[k] = (uint8_t)b;
    }
    p.area[2] = W - 1;
    p.area[3] = H - 1;
    p.count = (uint8_t)c->count;
    p.flags = c->count == 2 ? XG_PRIM_LINE : 0;
    return p;
}

static void draw(const XgPrim* p, uint32_t* rgba) {
    xgRasterize(p, 1, NULL, 0, 0, W, H, W, H, BACKGROUND, 0, rgba);
}

static void oneColour(const Case* c) {
    /* The pixels it covers, from a drawing in a middling colour: a full blue
     * that carries leaves the background's own value. */
    XgPrim p = prim(c, 100, 80, 60);
    draw(&p, covered);
    p = prim(c, c->rgb[0], c->rgb[1], c->rgb[2]);
    draw(&p, picture);
    int pixels = 0, wrong = 0, outside = 0;
    uint32_t first = 0;
    for (int i = 0; i < W * H; i++) {
        if (covered[i] == BACKGROUND) {
            outside += picture[i] != BACKGROUND;
            continue;
        }
        pixels++;
        if (picture[i] != c->colour && wrong++ == 0) {
            first = picture[i];
        }
    }
    EXPECTF(c->pixels ? pixels == c->pixels : pixels >= 100, "%d pixels", pixels);
    EXPECTF(wrong == 0, "%d of %d pixels, the first 0x%08X, not 0x%08X", wrong, pixels, (unsigned)first,
            (unsigned)c->colour);
    EXPECTF(outside == 0, "%d pixels", outside);
}

/* Black at the left to white at the right. */
static void shadedQuad(void) {
    static const Case quad = {"shaded quad", QUAD, {0, 0, 0}, 0, 0};
    static const struct {
        int x, y;
        uint32_t colour;
    } points[] = {{8, 8, 0xFF020202u}, {40, 20, 0xFF818181u}, {71, 39, 0xFFFDFDFDu}};
    at = quad.name;
    XgPrim p = prim(&quad, 0, 0, 0);
    p.flags = XG_PRIM_GOURAUD;
    p.r[1] = p.g[1] = p.b[1] = p.r[3] = p.g[3] = p.b[3] = 255;
    draw(&p, picture);
    for (int i = 0; i < (int)(sizeof(points) / sizeof(points[0])); i++) {
        uint32_t got = picture[points[i].y * W + points[i].x];
        EXPECTF(got == points[i].colour, "(%d,%d) is 0x%08X, not 0x%08X", points[i].x, points[i].y, (unsigned)got,
                (unsigned)points[i].colour);
    }
}

int main(void) {
    for (int i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++) {
        at = cases[i].name;
        oneColour(&cases[i]);
    }
    shadedQuad();
    if (failures) {
        fprintf(stderr, "map rasteriser: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("map rasteriser: %d checks passed\n", checks);
    return 0;
}
