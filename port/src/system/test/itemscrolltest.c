#include <stdio.h>
#include <string.h>
#include "main/game_state.h"
#include "menu/menu.h"

GameState gameState;
u16 itemListScrollThumbHeight, itemListScrollStep;
s32 itemListMaxPage;

static int checkScrollbar(const char* scenario, u16 height, s32 maxPage, u16 step) {
    computeItemListScrollBar(0, 0);
    if (itemListScrollThumbHeight == height && itemListMaxPage == maxPage &&
        itemListScrollStep == step) {
        return 0;
    }
    fprintf(stderr, "%s: got (height=%#x, max page=%d, step=%u), expected (%#x, %d, %u)\n",
            scenario, (unsigned)itemListScrollThumbHeight, itemListMaxPage,
            (unsigned)itemListScrollStep, (unsigned)height, maxPage, (unsigned)step);
    return 1;
}

int main(void) {
    static const struct {
        int slot;
        u16 height;
        s32 maxPage;
        u16 step;
    } cases[] = {
        { 15,  0x74,  0,    0 },
        { 16,  0x4A,  1, 4200 },
        { 17,  0x4A,  1, 4200 },
        { 18,  0x4A,  2, 2100 },
        { 149, 0x4A, 67,   62 },
    };
    u8* ids = gameState.m2026_inventory0Ids;
    ids[2] = 1;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char scenario[40];
        snprintf(scenario, sizeof(scenario), "last occupied slot %d", cases[i].slot);
        ids[cases[i].slot] = 2;
        if (checkScrollbar(scenario, cases[i].height, cases[i].maxPage, cases[i].step)) {
            return 1;
        }
        ids[cases[i].slot] = 0;
    }

    /* Keep the long-list outputs in place while clearing the inventory. */
    memset(ids, 0, sizeof(gameState.m2026_inventory0Ids));
    if (checkScrollbar("empty inventory after slot 149", 0x74, 0, 0)) {
        return 1;
    }
    puts("item scrollbar: all six cases passed");
    return 0;
}
