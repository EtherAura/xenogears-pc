/* The ready-made heroes' tables (heroes.h XgHeroTables) from the running
 * release's disc image, through the text system's read-only reader
 * (system/gametext_disc.c: never the drive's state), as party_game.c reads
 * the code table:
 *   - the new game's GameState: dir 0x10 file 3, not packed;
 *   - the level data's bundle: dir 0x12 file 2, the result screen's.
 * Both discs of a release hold the same two files. Not in the unit tests:
 * they bring their own tables. */

#include <stdlib.h>
#include <string.h>

#include "heroes.h"
#include "saves.h"
#include "system/gametext.h"

#define MENU_DIR 0x10
#define NEW_GAME 3
#define RESULT_DIR 0x12
#define LEVEL_DATA 2

static XgHeroTables tables; /* ready: read, and kept */

/* The tables from one image of this release's region; not ready where they cannot be read. */
static void readTables(GtImage* im) {
    const char* region = cardGameRegion() == 'J' ? "JP" : "US";
    tables.ready = 0;
    if (im == NULL || strcmp(gtImageRegion(im), region) != 0) return;
    int gameSize = 0, bundleSize = 0;
    uint8_t* game = gtImageFile(im, MENU_DIR, NEW_GAME, &gameSize);
    uint8_t* bundle = gtImageFile(im, RESULT_DIR, LEVEL_DATA, &bundleSize);
    xgHeroTablesInit(&tables, game, (size_t)gameSize, bundle, (size_t)bundleSize);
    free(game);
    free(bundle);
}

const XgHeroTables* xgHeroGameTables(void) {
    int disc = gtCurrentDisc();
    for (int i = 0; i < 2 && !tables.ready; i++, disc = 3 - disc) readTables(gtRetailImage(disc));
    return &tables;
}

const XgHeroTables* xgHeroImageTables(const char* path) {
    char why[256];
    GtImage* im = path != NULL && path[0] != '\0' ? gtImageOpen(path, why, sizeof why) : NULL;
    readTables(im);
    gtImageClose(im);
    return &tables;
}
