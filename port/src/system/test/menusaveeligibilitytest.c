#include <string.h>

#include "menu/menu.h"

s32 isSaveSlotUsable(s32 mode);
s32 findFirstUsableSaveSlot(s32 mode);

s32 saveCursorToSlot[256];

static MenuContext_32C cardContext;
static MenuContext menuContext = {
    .m32C_memoryCardContext = &cardContext,
};
MenuContext* gMenuContext = &menuContext;

static int checks;
#include "test/check.h"

int main(void) {
    for (int cursor = 15; cursor < 30; cursor++) {
        saveCursorToSlot[cursor] = cursor + 1;
    }
    cardContext.m4FE4_cardPresent[1] = 1;
    cardContext.m4F88_dirScanned[1] = 1;
    // The eligibility functions read a word spanning the scan flags and file counts.
    cardContext.m4F8A_fileCount[1] = 2;
    memset(cardContext.m4FAE_tileFiles, 0xFF, sizeof(cardContext.m4FAE_tileFiles));
    cardContext.m4FAE_tileFiles[17] = 16;
    cardContext.m4FAE_tileFiles[18] = 17;
    cardContext.m4F8E_isGameSave[18] = 1;

    CHECK(findFirstUsableSaveSlot(0) == 16);
    CHECK(findFirstUsableSaveSlot(1) == 17);
    CHECK(findFirstUsableSaveSlot(2) == 15);

    cardContext.m4F7C_cursor = 16;
    menuContext.m4D8_cardTilesMode = 0;
    CHECK(isSaveSlotUsable(0) == 1);
    CHECK(menuContext.m4D8_cardTilesMode == 2);
    menuContext.m4D8_cardTilesMode = 0;
    CHECK(isSaveSlotUsable(1) == 0);
    CHECK(menuContext.m4D8_cardTilesMode == 0);

    cardContext.m4F7C_cursor = 17;
    CHECK(isSaveSlotUsable(1) == 1);
    CHECK(menuContext.m4D8_cardTilesMode == 2);

    cardContext.m4F7C_cursor = 15;
    CHECK(isSaveSlotUsable(0) == 0);
    CHECK(isSaveSlotUsable(1) == 0);
    CHECK(isSaveSlotUsable(2) == 1);

    cardContext.m4FE4_cardPresent[1] = 0;
    for (int mode = 0; mode < 3; mode++) {
        menuContext.m4D8_cardTilesMode = 0;
        CHECK(findFirstUsableSaveSlot(mode) == 0xFF);
        CHECK(menuContext.m4D8_cardTilesMode == 2);
    }

    printf("menusaveeligibilitytest: %d checks passed\n", checks);
    return 0;
}
