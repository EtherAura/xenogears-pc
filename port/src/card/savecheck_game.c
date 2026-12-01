/* The save check's tables from the running release's disc image
 * (savecheck.h cardSaveGameTables), through the text system's read-only
 * reader (system/gametext.h: the image the game plays, never the drive's
 * state, as party_game.c reads the code table), and the menu's hooks
 * (pc_card.h). Not in the unit tests: they bring their own tables.
 *
 * What the save's ids index on the disc:
 *   - the menu's item bundle, dir 0x10 file 2 (loadSharedMenuData2,
 *     m_801C65F4.c:290-360): a u32 count and u32 offsets, each member LZSS
 *     with its size first. The tables (members 1-3 usable items, weapons,
 *     accessories, 0x10 bytes each; 17-20 Gear frames 0x18, armors 0x14,
 *     engines 0x10, accessories 0x1C; 43 Gear weapons 0x14) have that size
 *     over the record's entries; the text banks (15 the item descriptions,
 *     45-47 the parts' names, 53-56 the equipment descriptions, three per
 *     id) have the entries savecheck.c cardSaveBankIds counts;
 *   - the kernel text, 01/07: the names of items (bank 22), weapons (23),
 *     accessories (17), Gear accessories (50) and Gear weapons (51), and the
 *     character-code table (27);
 *   - the save screen's location lines, dir 0x11 file 1 (m_801C531C.c:534).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "card.h"
#include "common.h"
#include "party_record.h"
#include "pc_card.h"
#include "savecheck.h"
#include "saves.h"
#include "system/gametext.h"

#define MENU_DIR 0x10
#define MENU_ITEMS 2
#define LOCATION_DIR 0x11
#define LOCATION_FILE 1
#define KERNEL_DIR 0x01
#define KERNEL_TEXT 0x07
#define CODE_BANK 27

static uint32_t rd32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

/* A bundle's member k (1 on): u32 n, then n u32 offsets from the start. Its
 * bytes run to the file's end: the game decompresses a member with no bound,
 * and some streams end a few bytes into the next member. */
static const uint8_t* member(const uint8_t* f, int size, int k, int* bytes) {
    if (f == NULL || size < 8) return NULL;
    uint32_t n = rd32(f);
    if (k < 1 || (uint32_t)k > n || 4 + 4 * (uint32_t)k > (uint32_t)size) return NULL;
    uint32_t at = rd32(f + 4 * k);
    if (at > (uint32_t)size - 4) return NULL;
    *bytes = (int)((uint32_t)size - at);
    return f + at;
}

/* A table's entries: its LZSS size over the record's. */
static int tableEntries(const uint8_t* f, int size, int k, int record) {
    int bytes = 0;
    const uint8_t* m = member(f, size, k, &bytes);
    return m != NULL ? (int)(rd32(m) / (uint32_t)record) : 0;
}

/* A compressed text bank's ids (per entries each). */
static int menuBankIds(const uint8_t* f, int size, int k, int per) {
    int bytes = 0, outSize = 0;
    const uint8_t* m = member(f, size, k, &bytes);
    uint8_t* text = m != NULL ? gtLzss(m, bytes, &outSize) : NULL;
    int ids = text != NULL ? cardSaveBankIds(text, (size_t)outSize, per) : 0;
    free(text);
    return ids;
}

/* The kernel text's bank k (printDialogTextVar[k]: setupPrintDialogTextVar
 * skips the count). */
static const uint8_t* kernelBank(const uint8_t* text, int size, int k, int* bytes) {
    if (text == NULL || size < 8 || rd32(text) <= (uint32_t)k || 4 + 4 * ((uint32_t)k + 1) > (uint32_t)size) {
        return NULL;
    }
    uint32_t at = rd32(text + 4 + 4 * k);
    if (at >= (uint32_t)size) return NULL;
    *bytes = (int)((uint32_t)size - at);
    return text + at;
}

static int kernelBankIds(const uint8_t* text, int size, int k) {
    int bytes = 0;
    const uint8_t* bank = kernelBank(text, size, k, &bytes);
    return bank != NULL ? cardSaveBankIds(bank, (size_t)bytes, 1) : 0;
}

/* The smallest of the known counts (0 unknown); *all cleared if one is not. */
static int smallest(int* all, int n, const int* counts) {
    int least = 0;
    for (int i = 0; i < n; i++) {
        if (counts[i] <= 0) {
            *all = 0;
            continue;
        }
        if (least == 0 || counts[i] < least) least = counts[i];
    }
    return least;
}

/* One image's tables. 1 when everything was read. */
static int imageTables(GtImage* im, CardSaveTables* t, uint8_t codes[XG_PARTY_CODE_TABLE]) {
    memset(t, 0, sizeof(*t));
    const char* region = cardGameRegion() == 'J' ? "JP" : "US";
    if (im == NULL || strcmp(gtImageRegion(im), region) != 0) return 0;
    int all = 1;

    int size = 0;
    uint8_t* menu = gtImageFile(im, MENU_DIR, MENU_ITEMS, &size);
    int kernelSize = 0, packed = 0;
    uint8_t* raw = gtImageFile(im, KERNEL_DIR, KERNEL_TEXT, &packed);
    uint8_t* kernel = raw != NULL ? gtLzss(raw, packed, &kernelSize) : NULL;
    free(raw);

    const int items[] = {tableEntries(menu, size, 1, 0x10), kernelBankIds(kernel, kernelSize, 22),
                         menuBankIds(menu, size, 15, 1)};
    const int weapons[] = {tableEntries(menu, size, 2, 0x10), kernelBankIds(kernel, kernelSize, 23),
                           menuBankIds(menu, size, 53, 3)};
    const int accessories[] = {tableEntries(menu, size, 3, 0x10), kernelBankIds(kernel, kernelSize, 17),
                               menuBankIds(menu, size, 54, 3)};
    const int gearWeapons[] = {tableEntries(menu, size, 43, 0x14), kernelBankIds(kernel, kernelSize, 51),
                               menuBankIds(menu, size, 55, 3)};
    const int gearAccessories[] = {tableEntries(menu, size, 20, 0x1C), kernelBankIds(kernel, kernelSize, 50),
                                   menuBankIds(menu, size, 56, 3)};
    const int frames[] = {tableEntries(menu, size, 17, 0x18), menuBankIds(menu, size, 46, 1)};
    const int armors[] = {tableEntries(menu, size, 18, 0x14), menuBankIds(menu, size, 45, 1)};
    const int engines[] = {tableEntries(menu, size, 19, 0x10), menuBankIds(menu, size, 47, 1)};
#define LEAST(which, counts) t->limit[which] = smallest(&all, (int)(sizeof(counts) / sizeof(counts[0])), counts)
    LEAST(CARD_LIMIT_ITEMS, items);
    LEAST(CARD_LIMIT_WEAPONS, weapons);
    LEAST(CARD_LIMIT_ACCESSORIES, accessories);
    LEAST(CARD_LIMIT_GEAR_WEAPONS, gearWeapons);
    LEAST(CARD_LIMIT_GEAR_ACCESSORIES, gearAccessories);
    LEAST(CARD_LIMIT_GEAR_FRAMES, frames);
    LEAST(CARD_LIMIT_GEAR_ARMORS, armors);
    LEAST(CARD_LIMIT_GEAR_ENGINES, engines);
#undef LEAST
    free(menu);

    int bytes = 0;
    const uint8_t* table = kernelBank(kernel, kernelSize, CODE_BANK, &bytes);
    if (table != NULL && bytes >= XG_PARTY_CODE_TABLE) {
        memcpy(codes, table, XG_PARTY_CODE_TABLE);
        t->codes = codes;
    } else {
        all = 0;
    }
    free(kernel);

    uint8_t* lines = gtImageFile(im, LOCATION_DIR, LOCATION_FILE, &size);
    t->limit[CARD_LIMIT_LOCATIONS] = lines != NULL ? cardSaveLocationLimit(lines, (size_t)size) : 0;
    free(lines);
    if (t->limit[CARD_LIMIT_LOCATIONS] == 0) all = 0;
    return all;
}

int cardSaveGameTables(CardSaveTables* out) {
    static struct {
        int tried, complete;
        CardSaveTables tables;
        uint8_t codes[XG_PARTY_CODE_TABLE];
    } disc[2];
    int d = gtCurrentDisc();
    if (d < 1 || d > 2) d = 1;
    /* The tables are the same on both discs of a release: the other disc's
     * image serves when this one cannot be read. */
    for (int i = 0; i < 2; i++, d = 3 - d) {
        if (!disc[d - 1].tried) {
            disc[d - 1].tried = 1;
            disc[d - 1].complete = imageTables(gtRetailImage(d), &disc[d - 1].tables, disc[d - 1].codes);
            if (!disc[d - 1].complete) fprintf(stderr, "card: disc %d's tables for the save check are not all readable\n", d);
        }
        if (disc[d - 1].complete || i == 1) {
            *out = disc[d - 1].tables;
            return disc[d - 1].complete;
        }
    }
    return 0;
}

/* ---- the menu's hooks (pc_card.h) ----------------------------------------------------------------------------- */

s32 pcCardSaveLoadOk(const u8* block) {
    CardSaveTables tables;
    CardSaveWhy why;
    cardSaveGameTables(&tables);
    if (cardSaveCheck(block, &tables, &why)) return 1;
    fprintf(stderr, "card: a save is refused as damaged: %s\n", why.text);
    return 0;
}

void pcCardSaveTitleRead(const char* path, u8* frame) {
    /* "bu00:NAME" or "bu10:NAME": the slot and the file the scan listed. */
    if (path == NULL || strncmp(path, "bu", 2) != 0 || (path[2] != '0' && path[2] != '1') || path[4] != ':') return;
    int slot = path[2] - '0';
    const char* name = path + 5;
    const Card* c = &cards[slot];
    if (c->present && cardIsFormatted(c->data)) {
        /* The scan lays out m3_blockNumber tiles for the file
         * (m_801C8D78.c:221-224) in m4FAE_tileFiles[32], 16 a card, and draws
         * and counts them (m_801C8D78.c:2349, m_801E3088.c:1594): never more
         * than the file has, so the card's 15 blocks bound them. */
        int chain[CARD_BLOCKS];
        int first = cardFindFile(c->data, name);
        int blocks = first != 0 ? cardFileBlocks(c->data, first, chain, CARD_BLOCKS) : -1;
        if (blocks >= 0 && frame[3] > blocks) {
            fprintf(stderr, "card: %s: the title frame says %d blocks, the file has %d\n", path, frame[3], blocks);
            frame[3] = (u8)blocks;
        }
    }
    if (cardSaveRegionOfName(name) != cardGameRegion()) return;
    /* This game's saves: the save screen reads their summaries. */
    CardSaveTables tables;
    CardSaveWhy why;
    cardSaveGameTables(&tables);
    if (cardSaveSummaryCheck(frame, &tables, &why)) return;
    fprintf(stderr, "card: %s is left off the save screen as damaged: %s\n", path, why.text);
    frame[3] = 0; /* no tiles: the scan, the screen and the load pass it by */
    memset(frame + CARD_SAVE_DATA, 0, 0x100);
}
