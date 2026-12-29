/* Equipment names from the running release's image. Only the lists need
 * them: losing a bank must never prevent a party from being made. */
#include "heroes.h"

#include <stdlib.h>
#include <string.h>

#include "savecheck.h"
#include "system/gametext.h"

/* 01/07: kernel text banks, numbered from zero. 10/02: compressed
 * members of the menu's item bundle, numbered from one. */
static const struct {
    int first, last, kernel, menu;
} banks[XG_HERO_NAME_BANKS] = {
    {XG_HERO_WEAPON, XG_HERO_SHOTGUN_ROUNDS, 23, 0},
    {XG_HERO_CLOTHES, XG_HERO_RING, 17, 0},
    {XG_HERO_GEAR_WEAPON, XG_HERO_GEAR_SHOTGUN_ROUNDS, 51, 0},
    {XG_HERO_PART_1, XG_HERO_PART_3, 50, 0},
    {XG_HERO_FRAME, XG_HERO_FRAME, 0, 46},
    {XG_HERO_ENGINE, XG_HERO_ENGINE, 0, 47},
    {XG_HERO_ARMOR, XG_HERO_ARMOR, 0, 45},
};

const char* xgHeroName(const XgHeroTables* t, int place, int id) {
    if (!t->ready || id < 0 || id >= XG_HERO_ACCESSORIES) return "";
    if (place == XG_HERO_GEAR && id < XG_HERO_GEARS) return t->gearNames[id];
    for (int i = 0; i < XG_HERO_NAME_BANKS; i++) {
        if (place >= banks[i].first && place <= banks[i].last) return t->names[i][id];
    }
    return "";
}

/* The disc pads with spaces, including the ideographic space. The decoder
 * gives a line break as a space too. Keep only spaces between words. */
static void nameOf(const char* region, const uint8_t* text, int bytes, char* name) {
    char raw[XG_HERO_NAME_BYTES];
    if (!gtTextToUtf8(region, text, bytes, raw, sizeof(raw)) ||
        strstr(raw, "\xE2\x96\xA1")) return; /* the missing glyph */
    int n = 0, gap = 0;
    for (const char* s = raw; *s; s++) {
        if (*s == ' ' || !strncmp(s, "\xE3\x80\x80", 3)) {
            if (*s != ' ') s += 2;
            gap = 1;
            continue;
        }
        if (gap && n) name[n++] = ' ';
        name[n++] = *s;
        gap = 0;
    }
    name[n] = '\0';
}

static void readBank(XgHeroTables* t, int i, const char* region, const uint8_t* bank, int size) {
    int count = cardSaveBankIds(bank, size, 1);
    for (int id = 0; id < count && id < XG_HERO_ACCESSORIES; id++) {
        int at = bank[4 + 2 * id] | bank[5 + 2 * id] << 8;
        if (at < 4 + 2 * count || at >= size) continue;
        nameOf(region, bank + at, size - at, t->names[i][id]);
    }
}

/* A bad offset must not pick up a text in the following bank. */
static const uint8_t* kernelBank(const uint8_t* kernel, int bytes, int k, int* length) {
    int after;
    const uint8_t* bank = cardSaveKernelBank(kernel, bytes, k, length);
    if (!bank) return NULL;
    const uint8_t* next = cardSaveKernelBank(kernel, bytes, k + 1, &after);
    if (next && next >= bank) *length -= after;
    return bank;
}

void xgHeroReadNames(XgHeroTables* t, GtImage* image) {
    memset(t->names, 0, sizeof(t->names));
    memset(t->gearNames, 0, sizeof(t->gearNames));
    const char* region = gtImageRegion(image);
    int size = 0, bytes = 0;
    uint8_t* file = gtImageFile(image, 1, 7, &size);
    uint8_t* kernel = file ? gtLzss(file, size, &bytes) : NULL;
    free(file);
    /* The Gear names follow the eleven pilots in the new game's data,
     * in the same character codes (kernel bank 27). */
    int length;
    const uint8_t* codes = kernelBank(kernel, bytes, 27, &length);
    if (codes && length >= XG_PARTY_CODE_TABLE) {
        for (int g = 0; g < XG_HERO_GEARS; g++) {
            uint8_t text[XG_PARTY_NAME];
            if (xgHeroNewName(t, 11 + g, codes, text)) nameOf(region, text, sizeof(text), t->gearNames[g]);
        }
    }
    for (int i = 0; i < XG_HERO_NAME_BANKS; i++) {
        if (banks[i].menu) {
            uint8_t* packed = gtImageMember(image, 0x10, 2, banks[i].menu, &size);
            if (!packed) continue;
            int got = 0;
            uint8_t* data = gtLzss(packed, size + GT_MEMBER_SLACK, &got);
            free(packed);
            if (data) readBank(t, i, region, data, got);
            free(data);
        } else {
            const uint8_t* bank = kernelBank(kernel, bytes, banks[i].kernel, &length);
            if (bank) readBank(t, i, region, bank, length);
        }
    }
    free(kernel);
}
