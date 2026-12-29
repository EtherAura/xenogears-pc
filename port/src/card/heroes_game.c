/* The ready-made heroes' tables (heroes.h XgHeroTables) from the running
 * release's disc image, through the text system's read-only reader
 * (system/gametext_disc.c: never the drive's state), as party_game.c reads
 * the code table:
 *   - shops, items, Gear parts and the new game's GameState in directory 0x10
 *   - the result screen's level data in directory 0x12.
 * Both discs of a release hold the same tables. */

#include <stdlib.h>
#include <string.h>

#include "heroes.h"
#include "saves.h"
#include "system/gametext.h"

#define MENU_DIR 0x10
#define SHOPS 1
#define ITEM_DATA 2
#define NEW_GAME 3
#define RESULT_DIR 0x12
#define LEVEL_DATA 2

static XgHeroTables tables; /* ready: read, and kept */

/* The decoder can finish in the next member. Only the table itself belongs
 * here, even when the stream unpacks to more bytes. */
static int readMember(GtImage* im, int file, int member, void* table, size_t bytes) {
    int size, got;
    uint8_t* packed = gtImageMember(im, MENU_DIR, file, member, &size);
    if (packed == NULL) return 0;
    uint8_t* data = gtLzss(packed, size + GT_MEMBER_SLACK, &got);
    free(packed);
    int ok = data != NULL && got >= (int)bytes;
    if (ok) memcpy(table, data, bytes);
    free(data);
    return ok;
}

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
    if (!tables.ready) return;
    uint8_t shops[XG_HERO_SHOPS][92];
    uint8_t gearShops[XG_HERO_GEAR_SHOPS][100];
    tables.ready = readMember(im, ITEM_DATA, 1, tables.items, sizeof(tables.items)) &&
                   readMember(im, ITEM_DATA, 2, tables.weapons, sizeof(tables.weapons)) &&
                   readMember(im, ITEM_DATA, 3, tables.accessories, sizeof(tables.accessories)) &&
                   readMember(im, ITEM_DATA, 17, tables.frames, sizeof(tables.frames)) &&
                   readMember(im, ITEM_DATA, 18, tables.armors, sizeof(tables.armors)) &&
                   readMember(im, ITEM_DATA, 19, tables.engines, sizeof(tables.engines)) &&
                   readMember(im, ITEM_DATA, 20, tables.gearParts, sizeof(tables.gearParts)) &&
                   readMember(im, ITEM_DATA, 43, tables.gearWeapons, sizeof(tables.gearWeapons)) &&
                   readMember(im, SHOPS, 7, shops, sizeof(shops)) &&
                   readMember(im, SHOPS, 8, gearShops, sizeof(gearShops));
    if (tables.ready) {
        xgHeroStock(&tables, shops);
        xgHeroGearStock(&tables, gearShops);
        xgHeroReadNames(&tables, im);
    }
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
