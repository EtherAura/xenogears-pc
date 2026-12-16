#include <string.h>

#include "menu/menu.h"

void moveSaveCursorRight(s32 mode, s32 cur);
void moveSaveCursorLeft(s32 mode, s32 cur);
void moveSaveCursorDown(s32 mode, s32 cur);
void moveSaveCursorUp(s32 mode, s32 cur);

s32 saveCursorToSlot[256];

static MenuContext_32C cardContext;
static MenuContext menuContext = {
    .m32C_memoryCardContext = &cardContext,
};
MenuContext* gMenuContext = &menuContext;

static int checks;
static int failures;
#include "test/check.h"

static void resetGrid(s32 cursor, u8 card0, u8 card1) {
    memset(cardContext.m4FAE_tileFiles, 0xFF, sizeof(cardContext.m4FAE_tileFiles));
    memset(cardContext.m4F8E_isGameSave, 0, sizeof(cardContext.m4F8E_isGameSave));
    memset(cardContext.m4FE4_cardPresent, 1, sizeof(cardContext.m4FE4_cardPresent));
    cardContext.m4FE4_cardPresent[0] = card0;
    cardContext.m4FE4_cardPresent[1] = card1;
    cardContext.m4F7C_cursor = cursor;
}

static void occupyTile(s32 cursor, u8 isGameSave) {
    s32 slot = 29 - cursor;
    cardContext.m4FAE_tileFiles[slot] = 0;
    cardContext.m4F8E_isGameSave[slot] = isGameSave;
}

static void expectCursor(const char* name, s32 expected) {
    EXPECTF(cardContext.m4F7C_cursor == expected, "%s: expected cursor %d, got %d",
            name, expected, cardContext.m4F7C_cursor);
}

int main(void) {
    for (s32 cursor = 0; cursor < 30; cursor++) {
        saveCursorToSlot[cursor] = 29 - cursor;
    }

    resetGrid(4, 1, 1);
    occupyTile(7, 0);
    occupyTile(10, 1);
    moveSaveCursorRight(0, 4);
    expectCursor("Right accepts foreign file", 7);

    resetGrid(4, 1, 1);
    occupyTile(7, 0);
    occupyTile(10, 1);
    moveSaveCursorRight(1, 4);
    expectCursor("Right skips foreign file", 10);

    resetGrid(13, 1, 1);
    occupyTile(10, 0);
    occupyTile(7, 1);
    moveSaveCursorLeft(0, 13);
    expectCursor("Left accepts foreign file", 10);

    resetGrid(13, 1, 1);
    occupyTile(10, 0);
    occupyTile(7, 1);
    moveSaveCursorLeft(1, 13);
    expectCursor("Left skips foreign file", 7);

    resetGrid(4, 1, 1);
    occupyTile(8, 1);
    moveSaveCursorRight(1, 4);
    expectCursor("Right falls back to next slot", 8);

    resetGrid(25, 1, 1);
    occupyTile(21, 1);
    moveSaveCursorLeft(1, 25);
    expectCursor("Left falls back to previous slot", 21);

    resetGrid(4, 1, 1);
    occupyTile(5, 0);
    occupyTile(9, 0);
    occupyTile(7, 1);
    moveSaveCursorDown(1, 4);
    expectCursor("Down skips foreign file", 7);

    resetGrid(10, 1, 1);
    occupyTile(5, 0);
    occupyTile(9, 0);
    occupyTile(7, 1);
    moveSaveCursorUp(1, 10);
    expectCursor("Up skips foreign file", 7);

    resetGrid(4, 1, 1);
    moveSaveCursorRight(1, 4);
    expectCursor("Right stays on empty grid", 4);

    resetGrid(12, 1, 1);
    moveSaveCursorRight(2, 12);
    expectCursor("Right crosses to card 1", 15);

    resetGrid(15, 1, 1);
    moveSaveCursorLeft(2, 15);
    expectCursor("Left crosses to card 0", 12);

    resetGrid(14, 1, 1);
    moveSaveCursorDown(2, 14);
    expectCursor("Down crosses to card 1", 15);

    resetGrid(15, 1, 1);
    moveSaveCursorUp(2, 15);
    expectCursor("Up crosses to card 0", 14);

    resetGrid(12, 1, 0);
    moveSaveCursorRight(2, 12);
    expectCursor("Right blocked by absent card 1", 12);

    resetGrid(14, 1, 0);
    moveSaveCursorDown(2, 14);
    expectCursor("Down blocked by absent card 1", 14);

    resetGrid(15, 0, 1);
    moveSaveCursorLeft(2, 15);
    expectCursor("Left blocked by absent card 0", 15);

    resetGrid(15, 0, 1);
    moveSaveCursorUp(2, 15);
    expectCursor("Up blocked by absent card 0", 15);

    resetGrid(29, 1, 1);
    moveSaveCursorRight(2, 29);
    expectCursor("Right stays at last cursor", 29);

    resetGrid(29, 1, 1);
    moveSaveCursorDown(2, 29);
    expectCursor("Down stays at last cursor", 29);

    resetGrid(0, 1, 1);
    moveSaveCursorLeft(2, 0);
    expectCursor("Left stays at first cursor", 0);

    resetGrid(0, 1, 1);
    moveSaveCursorUp(2, 0);
    expectCursor("Up stays at first cursor", 0);

    printf("menusavegridtest: %d/%d checks passed\n", checks - failures, checks);
    return failures != 0;
}
