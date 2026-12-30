/* The arena's Gear list, read without loading Battling into the game. */
#include "battling_gears.h"
#include "files.h"

#include <stdlib.h>
#include <string.h>

static uint32_t rd32(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint8_t* unpack(XgDisc* disc, int dir, int file, int* size) {
    int bytes;
    uint8_t* packed = xgDiscReadFile(disc, dir, file, 8 << 20, &bytes);
    if (!packed) return NULL;
    /* The last sector may have less than the decoder's 16 bytes of padding. */
    int room = ((bytes + 2047) & ~2047) - bytes;
    uint8_t* data = room < 16 ? xgLzssDecompressIn(packed, bytes, room, size)
                              : xgLzssDecompress(packed, bytes, size);
    free(packed);
    return data;
}

static void readName(char* out, size_t cap, const uint8_t* data, size_t size, uint32_t base, uint32_t address) {
    out[0] = '\0';
    if (address < base || address - base >= size) return;
    size_t at = address - base;
    for (size_t i = 0; i < cap && i < size - at; i++) {
        uint8_t c = data[at + i];
        if (!c) {
            memcpy(out, data + at, i + 1);
            return;
        }
        if (c < 32 || c > 126) return;
    }
}

int xgBattlingGearNames(XgDisc* disc, XgBattlingGear out[49]) {
    if (!disc || !out) return 0;
    int us = strcmp(xgDiscRegion(disc), "US") == 0;
    uint32_t base = us ? 0x8006FAF0 : 0x8006F180;
    uint32_t table = (us ? 0x80091964 : 0x80090FA0) - base;
    int size;
    uint8_t* program = unpack(disc, 1, 0x0D, &size);
    if (!program || size < 0 || (uint32_t)size < table + 49 * 12) {
        free(program);
        return 0;
    }
    memset(out, 0, 49 * sizeof(*out));
    for (int i = 0; i < 49; i++) {
        const uint8_t* entry = program + table + 12 * i;
        uint32_t id = rd32(entry);
        if (id >= 49) continue;
        XgBattlingGear* gear = &out[id];
        readName(gear->model, sizeof gear->model, program, (size_t)size, base, rd32(entry + 4));
        readName(gear->name, sizeof gear->name, program, (size_t)size, base, rd32(entry + 8));
    }
    free(program);
    return 49;
}

int xgBattlingGears(XgDisc* disc, XgBattlingGear out[49]) {
    if (!xgBattlingGearNames(disc, out)) return 0;
    int size;
    uint8_t* data = unpack(disc, 0x30, 3, &size);
    if (!data) return 0;
    /* The second offset in the startup bundle points to BattlingGearDef[49]. */
    uint32_t table = size >= 12 ? rd32(data + 8) : 0;
    if (table < 12 || table > (uint32_t)size || (uint32_t)size - table < 49 * 0x20) {
        free(data);
        return 0;
    }
    for (int i = 0; i < 49; i++) {
        const uint8_t* p = data + table + 0x20 * i + 4;
        out[i].unlock = p[0] | p[1] << 8;
    }
    free(data);
    return 49;
}

int xgBattlingGearOpen(const XgBattlingGear* gear, int progress, int all) {
    /* buildBattlingGearList compares inclusively. Gear 22 (999) is a prize
     * for clearing the arena, never a story unlock, even at progress 1000. */
    return gear && (all || (gear->unlock != 999 && gear->unlock <= progress));
}
