#include "menu/menu.h"

static MenuContext_33C drawFlags = { .m30_partyMemberId = { 2, 0xFF, 5 } };
static MenuContext menuContext = { .m33C_drawFlags = &drawFlags };
MenuContext* gMenuContext = &menuContext;

static int checks;
#include "test/check.h"

int main(void) {
    enum { DOWN = 0, UP = 1 };

    CHECK(findNextPartySlot(0, DOWN, 0) == 2); /* skip slot 1 */
    CHECK(findNextPartySlot(2, DOWN, 0) == 0); /* wrap forward */
    CHECK(findNextPartySlot(2, UP, 0) == 0);   /* skip slot 1 */
    CHECK(findNextPartySlot(0, UP, 0) == 2);   /* wrap backward */

    drawFlags.m30_partyMemberId[0] = 0xFF;
    drawFlags.m30_partyMemberId[1] = 2;
    drawFlags.m30_partyMemberId[2] = 0xFF;
    CHECK(findNextPartySlot(1, DOWN, 0) == 1);
    CHECK(findNextPartySlot(1, UP, 0) == 1);

    printf("menu item recipient: %d checks passed\n", checks);
    return 0;
}
