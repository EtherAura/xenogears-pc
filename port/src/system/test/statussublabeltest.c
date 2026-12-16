#include <string.h>

#include "menu/menu.h"

enum { GROUP_COUNT = 3, LABEL_COUNT = 6 };

s32 initStatusMenuSub0LabelX[GROUP_COUNT] = { 32, 74, 118 };
s32 initStatusMenuSub0LabelY[GROUP_COUNT] = { 43, 81, 125 };
s32 cursorPosXTable[11] = { [7] = 51, 96, 137 };
s32 cursorPosYTable[11] = { [7] = 67, 102, 151 };
s32 selectedSubMenuLabelOffsetX[GROUP_COUNT] = { 5, -8, 12 };
u8 saveGameMainMenuConfig6[1];

static MenuContext_33C drawFlags;
static MenuContext menuContext = { .m33C_drawFlags = &drawFlags };
MenuContext* gMenuContext = &menuContext;

static const u8 labelWidths[LABEL_COUNT] = { 19, 27, 36, 43, 52, 64 };
static struct {
    SVECTOR* vertices;
    u16 x, y, width, height;
} vertexCalls[GROUP_COUNT];
static int vertexCallCount;

void setupMenuContext4E0(MenuContext_4E0* labels, u8* config, s32 startY, s32 count) {
    /* The fixture seeds its own widths and needs no glyph data. */
    (void)labels;
    (void)config;
    (void)startY;
    (void)count;
}

void initMemoryCardPolyVerts(SVECTOR* vertices, u16 x, u16 y, u16 width, u16 height) {
    if (vertexCallCount < GROUP_COUNT) {
        vertexCalls[vertexCallCount].vertices = vertices;
        vertexCalls[vertexCallCount].x = x;
        vertexCalls[vertexCallCount].y = y;
        vertexCalls[vertexCallCount].width = width;
        vertexCalls[vertexCallCount].height = height;
    }
    vertexCallCount++;
}

static int checks;
#include "test/check.h"

static int checkShow(u8 parity) {
    static const u8 initialFlags[GROUP_COUNT] = { 3, 0, 7 };
    menuContext.m308_oddOrEven = parity;
    vertexCallCount = 0;
    for (int i = 0; i < GROUP_COUNT; i++) {
        MenuContext_4E0* label = &menuContext.mAE0_subMenuLabels[i + GROUP_COUNT];
        drawFlags.m14_drawSubMenuLabels[i] = initialFlags[i];
        drawFlags.m14_drawSubMenuLabels[i + GROUP_COUNT] = 0;
        label->m7D_oddOrEven = 1 - parity;
        label->m7F_transformEnabled = 0;
    }

    initStatusMenuSub0(1);

    CHECK(vertexCallCount == GROUP_COUNT);
    for (int i = 0; i < GROUP_COUNT; i++) {
        int index = i + GROUP_COUNT;
        const MenuContext_4E0* label = &menuContext.mAE0_subMenuLabels[index];
        CHECK(vertexCalls[i].vertices == label->m50_vertex);
        CHECK(vertexCalls[i].x == initStatusMenuSub0LabelX[i]);
        CHECK(vertexCalls[i].y == initStatusMenuSub0LabelY[i]);
        CHECK(vertexCalls[i].width == labelWidths[index]);
        CHECK(vertexCalls[i].height == 0xD);
        CHECK(label->m7D_oddOrEven == parity);
        CHECK(label->m7F_transformEnabled == 1);
        CHECK(drawFlags.m14_drawSubMenuLabels[index] == 1);
        CHECK(drawFlags.m14_drawSubMenuLabels[i] == initialFlags[i]);
    }
    return 0;
}

static int checkSelection(u8 selection, u8 parity) {
    MenuContext_4E0* label = &menuContext.mAE0_subMenuLabels[selection];
    POLY_FT4* poly = &label->m0_polys[parity];
    POLY_FT4* other = &label->m0_polys[1 - parity];
    POLY_FT4 sentinel;
    s32 left = cursorPosXTable[selection + 7] + 0x16 + selectedSubMenuLabelOffsetX[selection];
    s32 right = left + labelWidths[selection];
    s32 top = cursorPosYTable[selection + 7] - 0x22;
    s32 bottom = cursorPosYTable[selection + 7] - 0x15;

    menuContext.m338_currentSelectedSubMenuEntry = selection;
    menuContext.m308_oddOrEven = parity;
    label->m7D_oddOrEven = 1 - parity;
    memset(poly, 0, sizeof(*poly));
    memset(&sentinel, 0x5A, sizeof(sentinel));
    memcpy(other, &sentinel, sizeof(*other));
    for (int i = 0; i < GROUP_COUNT; i++) {
        drawFlags.m14_drawSubMenuLabels[i] = 2;
    }

    setupStatusMenuForCharacter4();

    for (int i = 0; i < GROUP_COUNT; i++) {
        CHECK(drawFlags.m14_drawSubMenuLabels[i] == (i == selection));
    }
    CHECK(poly->x0 == left && poly->x2 == left);
    CHECK(poly->x1 == right && poly->x3 == right);
    CHECK(poly->y0 == top && poly->y1 == top);
    CHECK(poly->y2 == bottom && poly->y3 == bottom);
    CHECK(memcmp(other, &sentinel, sizeof(*other)) == 0);
    CHECK(label->m7D_oddOrEven == parity);
    return 0;
}

int main(void) {
    for (int i = 0; i < LABEL_COUNT; i++) {
        menuContext.mAE0_subMenuLabels[i].m7E_stringWidth = labelWidths[i];
    }
    for (u8 parity = 0; parity < 2; parity++) {
        CHECK(checkShow(parity) == 0);
        for (u8 selection = 0; selection < GROUP_COUNT; selection++) {
            CHECK(checkSelection(selection, parity) == 0);
        }
    }

    memset(drawFlags.m14_drawSubMenuLabels, 1, sizeof(drawFlags.m14_drawSubMenuLabels));
    hideSubMenuLabels();
    for (int i = 0; i < LABEL_COUNT; i++) {
        CHECK(drawFlags.m14_drawSubMenuLabels[i] == 0);
    }
    printf("statussublabeltest: %d checks passed\n", checks);
    return 0;
}
