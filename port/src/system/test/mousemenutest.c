/* Menu mouse pointing with synthetic command and item cursor positions. */
#include "menu/menu.h"
#include "pc_wide.h"
#include "system/mouse.h"

static int checks;
#include "test/check.h"

enum { COMMAND_COUNT = 7, UP = 0x1000, RIGHT = 0x2000, DOWN = 0x4000, LEFT = 0x8000 };
enum {
    ITEM_LEFT = 0x18, ITEM_TOP = 12,
    ITEM_WIDTH = 0x88, ITEM_HEIGHT = 16,
    ITEM_COLUMNS = 2, ITEM_ROWS = 8,
    ITEM_RIGHT = ITEM_LEFT + ITEM_COLUMNS * ITEM_WIDTH,
    ITEM_BOTTOM = ITEM_TOP + ITEM_ROWS * ITEM_HEIGHT,
};

static MenuContext_33C drawFlags = {.m9_drawMainMenu = 1, .m4_drawCursor = 1};
static MenuContext_350 mainMenu = {.m1192_dimmed = 0};
static MenuContext_444 pointerGlyph;
static MenuContext menu = {
    .m329_animationState = 0,
    .m33C_drawFlags = &drawFlags,
    .m350_mainMenu = &mainMenu,
    .m444_pointerGlyphs = {&pointerGlyph},
};

MenuContext* gMenuContext = &menu;
u8 menuToEnter;
int pcWideView;
static int wideMode = PC_WIDE_MENU;
s32 cursorPosXTable[11] = {64, 64, 64, 64, 64, 64, 64};
s32 cursorPosYTable[11] = {32, 64, 96, 128, 160, 192, 224};

int pcWideGetMode(void) {
    return wideMode;
}

static int checkHit(float x, float y, int target, int steps) {
    MousePlan plan = {.count = MOUSE_PLAN_MAX, .checkArg = -1};
    int count = steps < 0 ? -steps : steps;
    unsigned short direction = steps < 0 ? DOWN : UP;

    CHECK(mouseMenuPoint(x, y, &plan) == 1);
    CHECK(plan.count == count);
    for (int i = 0; i < count; i++) {
        CHECK(plan.bits[i] == direction);
    }
    CHECK(plan.confirm == 1);
    CHECK(plan.check == MOUSE_CHECK_MENU_ENTRY);
    CHECK(plan.checkArg == target);
    return 0;
}

static int checkMiss(float x, float y) {
    MousePlan plan = {.count = 1};
    CHECK(mouseMenuPoint(x, y, &plan) == -1);
    CHECK(plan.count == 0);
    return 0;
}

static int checkMainMenuEdges(void) {
    static const struct {
        const char* name;
        int hitX, hitY;
        int missX, missY;
    } edges[] = {
        {"left", -9, 0, -10, 0},
        {"right", 66, 0, 67, 0},
        {"top", 0, -13, 0, -14},
        {"bottom", 0, 10, 0, 11},
    };
    const int target = 3;
    const float x = cursorPosXTable[target], y = cursorPosYTable[target];

    for (size_t i = 0; i < sizeof edges / sizeof edges[0]; i++) {
        if (checkHit(x + edges[i].hitX, y + edges[i].hitY, target, 3) ||
            checkMiss(x + edges[i].missX, y + edges[i].missY)) {
            fprintf(stderr, "main-menu %s edge at entry %d\n", edges[i].name, target);
            return 1;
        }
    }
    return 0;
}

static void placeItemCursor(int row, int column) {
    /* The pointer glyph vertices are stored relative to (0xA0, 0x70). */
    pointerGlyph.m50_vertex[0].vx = 0x1C + ITEM_WIDTH * column - 0xA0;
    pointerGlyph.m50_vertex[0].vy = 0x11 + ITEM_HEIGHT * row - 0x70;
}

static int checkMainMenuReadiness(void) {
    const int target = 0;
    const float x = cursorPosXTable[target], y = cursorPosYTable[target];
    MousePlan plan = {.count = MOUSE_PLAN_MAX};

    menu.m336_menuSelectedEntry = target;
    CHECK(mouseMenuCheck(MOUSE_CHECK_MENU_ENTRY, target) == 1);
    CHECK(mouseMenuCheck(MOUSE_CHECK_NONE, target) == 0);
    CHECK(mouseMenuCheck(MOUSE_CHECK_TARGET, target) == 0);
    menu.m336_menuSelectedEntry = 1;
    CHECK(mouseMenuCheck(MOUSE_CHECK_MENU_ENTRY, target) == 0);
    menu.m336_menuSelectedEntry = target;

    menu.m329_animationState = 1;
    CHECK(checkMiss(x, y) == 0);
    CHECK(mouseMenuCheck(MOUSE_CHECK_MENU_ENTRY, target) == 0);
    menu.m329_animationState = 0;

    drawFlags.m4_drawCursor = 0;
    CHECK(checkMiss(x, y) == 0);
    CHECK(mouseMenuCheck(MOUSE_CHECK_MENU_ENTRY, target) == 0);
    drawFlags.m4_drawCursor = 1;

    wideMode = PC_WIDE_FIELD;
    CHECK(mouseMenuPoint(x, y, &plan) == 0);
    CHECK(plan.count == 0);
    wideMode = PC_WIDE_MENU;
    return 0;
}

static int checkItemReadiness(void) {
    const int target = 7;
    MousePlan plan = {.count = MOUSE_PLAN_MAX};
    pointerGlyph.m75_oddOrEven = 1;
    pointerGlyph.m0_polys[0].r0 = 0x80;
    pointerGlyph.m0_polys[1].r0 = 0x80;

    placeItemCursor(3, 1);
    CHECK(mouseMenuCheck(MOUSE_CHECK_ITEM, target) == 1);
    placeItemCursor(3, 0);
    CHECK(mouseMenuCheck(MOUSE_CHECK_ITEM, target) == 0);
    placeItemCursor(3, 1);

    pointerGlyph.m0_polys[1].r0 = 0x21;
    CHECK(mouseMenuPoint(ITEM_LEFT + ITEM_WIDTH, ITEM_TOP + 3 * ITEM_HEIGHT, &plan) == 0);
    CHECK(plan.count == 0);
    CHECK(mouseMenuCheck(MOUSE_CHECK_ITEM, target) == 0);
    return 0;
}

static int checkItemHit(int x, int y, int target, int rowSteps, unsigned short columnMove) {
    MousePlan plan = {.count = MOUSE_PLAN_MAX, .checkArg = -1};
    int verticalCount = rowSteps < 0 ? -rowSteps : rowSteps;
    unsigned short verticalMove = rowSteps < 0 ? UP : DOWN;

    CHECK(mouseMenuPoint(x, y, &plan) == 1);
    CHECK(plan.count == verticalCount + (columnMove != 0));
    for (int i = 0; i < verticalCount; i++) {
        CHECK(plan.bits[i] == verticalMove);
    }
    if (columnMove != 0) {
        CHECK(plan.bits[verticalCount] == columnMove);
    }
    CHECK(plan.confirm == 1);
    CHECK(plan.check == MOUSE_CHECK_ITEM);
    CHECK(plan.checkArg == target);
    return 0;
}

static int checkItemList(void) {
    static const int outsideClick[][2] = {
        {ITEM_RIGHT, ITEM_TOP}, {ITEM_LEFT, ITEM_BOTTOM},
        {ITEM_LEFT - 1, ITEM_TOP}, {ITEM_RIGHT + 1, ITEM_TOP},
        {ITEM_LEFT, ITEM_TOP - 1}, {ITEM_LEFT, ITEM_BOTTOM + 1},
    };
    /* Use glyphs far enough out that rounding cannot select an edge cell. */
    static const int outsideCursor[][2] = {
        {0, -2}, {0, ITEM_COLUMNS}, {-2, 0}, {ITEM_ROWS, 0},
    };

    cursorPosYTable[1] = 64;
    menu = (MenuContext){
        .m33C_drawFlags = &drawFlags,
        .m350_mainMenu = &mainMenu,
        .m444_pointerGlyphs = {&pointerGlyph},
    };
    drawFlags = (MenuContext_33C){.m48_draw42C = 1, .m50_draw444 = {1}};
    mainMenu = (MenuContext_350){.m1192_dimmed = 1};
    pointerGlyph = (MenuContext_444){0};
    menuToEnter = 0;
    pcWideView = 0;

    placeItemCursor(0, 0);
    if (checkItemHit(ITEM_RIGHT - 1, ITEM_BOTTOM - 1, 15, 7, RIGHT)) {
        return 1;
    }
    placeItemCursor(7, 1);
    if (checkItemHit(ITEM_LEFT, ITEM_TOP, 0, -7, LEFT)) {
        return 1;
    }
    placeItemCursor(3, 1);
    if (checkItemHit(ITEM_LEFT + ITEM_WIDTH, ITEM_TOP + 3 * ITEM_HEIGHT, 7, 0, 0)) {
        return 1;
    }

    placeItemCursor(0, 0);
    if (checkItemHit(ITEM_LEFT + ITEM_WIDTH - 1, ITEM_TOP, 0, 0, 0) ||
        checkItemHit(ITEM_LEFT + ITEM_WIDTH, ITEM_TOP, 1, 0, RIGHT)) {
        return 1;
    }
    for (int row = 1; row < ITEM_ROWS; row++) {
        int split = ITEM_TOP + row * ITEM_HEIGHT;
        if (checkItemHit(ITEM_LEFT, split - 1, 2 * (row - 1), row - 1, 0) ||
            checkItemHit(ITEM_LEFT, split, 2 * row, row, 0)) {
            fprintf(stderr, "item-list split before row %d\n", row);
            return 1;
        }
    }

    for (size_t i = 0; i < sizeof outsideClick / sizeof outsideClick[0]; i++) {
        if (checkMiss(outsideClick[i][0], outsideClick[i][1])) {
            fprintf(stderr, "click outside item list at (%d, %d)\n",
                    outsideClick[i][0], outsideClick[i][1]);
            return 1;
        }
    }
    for (size_t i = 0; i < sizeof outsideCursor / sizeof outsideCursor[0]; i++) {
        placeItemCursor(outsideCursor[i][0], outsideCursor[i][1]);
        if (checkMiss(ITEM_LEFT, ITEM_TOP)) {
            fprintf(stderr, "item cursor outside grid at row %d, column %d\n",
                    outsideCursor[i][0], outsideCursor[i][1]);
            return 1;
        }
    }
    return 0;
}

int main(void) {
    /* Signed shortest paths by forward offset. Each command has the same
     * offsets, and the seven-entry ring has no equal-length paths. */
    static const int shortestSteps[COMMAND_COUNT] = {0, 1, 2, 3, -3, -2, -1};
    for (int current = 0; current < COMMAND_COUNT; current++) {
        menu.m336_menuSelectedEntry = current;
        for (int offset = 0; offset < COMMAND_COUNT; offset++) {
            int target = (current + offset) % COMMAND_COUNT;
            if (checkHit(cursorPosXTable[target], cursorPosYTable[target], target, shortestSteps[offset])) {
                fprintf(stderr, "main-menu plan from entry %d to entry %d\n", current, target);
                return 1;
            }
        }
    }

    for (int target = 0; target < COMMAND_COUNT; target++) {
        if (checkMiss(cursorPosXTable[target] - 10, cursorPosYTable[target])) {
            fprintf(stderr, "click beside main-menu entry %d\n", target);
            return 1;
        }
    }

    menu.m336_menuSelectedEntry = 0;
    if (checkMainMenuEdges()) {
        return 1;
    }

    pcWideView = 80;
    if (checkHit(cursorPosXTable[1] - pcWideView, cursorPosYTable[1], 1, 1) ||
        checkMiss(cursorPosXTable[1], cursorPosYTable[1])) {
        return 1;
    }
    pcWideView = 0;

    /* The first two hitboxes overlap, with vertical centers 31 and 39. */
    cursorPosYTable[1] = 40;
    if (checkHit(cursorPosXTable[0], 35.5f, 1, 1) ||
        checkHit(cursorPosXTable[0], 35.0f, 0, 0)) {
        return 1;
    }

    if (checkMainMenuReadiness()) {
        return 1;
    }

    if (checkItemList()) {
        return 1;
    }

    if (checkItemReadiness()) {
        return 1;
    }

    printf("mousemenutest: %d checks passed across %d main-menu command pairs and menu hitbox and movement cases\n",
           checks, COMMAND_COUNT * COMMAND_COUNT);
    return 0;
}
