/* The settings menu's dialogue text colours (uidata.c uiGameFontColors): the
 * body is entry 1 of the text CLUT and the outline entry 2, read on every call.
 * fontPalettes is defined here with synthetic values, a distinct one per
 * entry, so a swapped or shifted index reads the wrong one. */
#include <stdint.h>

#include "common.h"

static int checks;
#include "test/check.h"

/* As port/src/ui/assets.cpp declares it. */
void uiGameFontColors(uint16_t* body, uint16_t* outline);

/* src/main/dialog.c's in the game; uidata.c reads it by name. */
u16 fontPalettes[32];

int main(void) {
    uint16_t body = 0, outline = 0;

    for (int i = 0; i < 32; i++) {
        fontPalettes[i] = (u16)(0x1000 + i);
    }
    uiGameFontColors(&body, &outline);
    CHECK(body == fontPalettes[1]);
    CHECK(outline == fontPalettes[2]);

    /* A second call follows the CLUT as it is now, not a copy from the first. */
    fontPalettes[1] = 0x7C1F;
    fontPalettes[2] = 0x03E0;
    uiGameFontColors(&body, &outline);
    CHECK(body == 0x7C1F);
    CHECK(outline == 0x03E0);

    printf("uidatatest: %d checks passed\n", checks);
    return 0;
}
