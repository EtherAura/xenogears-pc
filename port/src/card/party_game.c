/* The running release's character-code table (party.h xgPartyGameCodes),
 * from its disc image through the text system's read-only reader
 * (system/gametext_disc.c): the kernel text, 01/07, LZSS, an offset bundle
 * (u32 n, n u32 offsets) whose member at printDialogTextVar[27] (the 28th
 * offset: setupPrintDialogTextVar skips the count) is the table the game's
 * decodeCharacterCodes reads (savecheck.h cardSaveKernelBank finds it). Not in
 * the unit tests: they bring their own. xgPartyImageCodes reads it from a
 * given image instead (an online session's process, before the game has opened
 * its disc: netplay.c). */

#include <stdlib.h>
#include <string.h>

#include "party.h"
#include "savecheck.h"
#include "saves.h"
#include "system/gametext.h"

#define KERNEL_DIR 0x01
#define KERNEL_TEXT 0x07
#define CODE_BANK 27

/* The table from one image of this release's region. */
static int imageCodes(GtImage* im, uint8_t codes[XG_PARTY_CODE_TABLE]) {
    const char* region = cardGameRegion() == 'J' ? "JP" : "US";
    if (im == NULL || strcmp(gtImageRegion(im), region) != 0) return 0;
    int packed = 0, size = 0, bytes = 0;
    uint8_t* file = gtImageFile(im, KERNEL_DIR, KERNEL_TEXT, &packed);
    uint8_t* text = file != NULL ? gtLzss(file, packed, &size) : NULL;
    free(file);
    const uint8_t* table = cardSaveKernelBank(text, size, CODE_BANK, &bytes);
    int ok = table != NULL && bytes >= XG_PARTY_CODE_TABLE;
    if (ok) memcpy(codes, table, XG_PARTY_CODE_TABLE);
    free(text);
    return ok;
}

int xgPartyGameCodes(uint8_t codes[XG_PARTY_CODE_TABLE]) {
    int disc = gtCurrentDisc();
    for (int i = 0; i < 2; i++, disc = 3 - disc) {
        if (imageCodes(gtRetailImage(disc), codes)) return 1;
    }
    return 0;
}

int xgPartyImageCodes(const char* path, uint8_t codes[XG_PARTY_CODE_TABLE]) {
    char why[256];
    GtImage* im = path != NULL && path[0] != '\0' ? gtImageOpen(path, why, sizeof why) : NULL;
    int ok = imageCodes(im, codes);
    gtImageClose(im);
    return ok;
}
