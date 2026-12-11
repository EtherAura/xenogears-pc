#include <string.h>

#include "main/game_state.h"
#include "menu/menu.h"
#include "test/check.h"

void initNameEntryBuffers(u8* dst, u8* name);
u8 getNameEntryLength(u8* p);

GameState gameState;
u8 g_menuOpenArg;

static int checks;

int main(void) {
    enum { slot = 3, bufferSize = 20, before = 0xA5, after = 0x5A };
    const u8 expectedText[bufferSize] = {
        0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A,
        0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13, 0x14,
    };
    const u8 expectedCodes[bufferSize] = {
        0x1C, 0x00, 0x1C, 0x00, 0x1C, 0x00, 0x1C, 0x00, 0x1C, 0x00,
        0x1C, 0x00, 0x1C, 0x00, 0x1C, 0x00, 0x1C, 0x00, 0x1F, 0x00,
    };
    u8 guardedCodes[bufferSize + 2] = {before, [bufferSize + 1] = after};
    u8 guardedText[bufferSize + 2] = {before, [bufferSize + 1] = after};
    u8* codes = guardedCodes + 1;
    u8* text = guardedText + 1;

    g_menuOpenArg = slot;
    memset(gameState.m0_names[slot - 1], 0x42, bufferSize);
    memcpy(gameState.m0_names[slot], expectedText, bufferSize);
    memset(gameState.m0_names[slot + 1], 0x63, bufferSize);
    memset(codes, 0xCC, bufferSize);

    initNameEntryBuffers(codes, text);

    CHECK(memcmp(text, expectedText, bufferSize) == 0);
    CHECK(memcmp(codes, expectedCodes, bufferSize) == 0);
    CHECK(guardedCodes[0] == before);
    CHECK(guardedCodes[bufferSize + 1] == after);
    CHECK(guardedText[0] == before);
    CHECK(guardedText[bufferSize + 1] == after);
    CHECK(getNameEntryLength(codes) == 9);

    codes[0] = 0x1F;
    CHECK(getNameEntryLength(codes) == 0);

    const u8 mixedPairs[] = {0x1F, 0x01, 0x00, 0x00, 0x1F, 0x00};
    memcpy(codes, mixedPairs, sizeof(mixedPairs));
    CHECK(getNameEntryLength(codes) == 2);

    memcpy(codes, expectedCodes, bufferSize);
    codes[bufferSize - 2] = 0x1C;
    CHECK(getNameEntryLength(codes) == 10);

    printf("name entry buffers: %d checks passed\n", checks);
    return 0;
}
