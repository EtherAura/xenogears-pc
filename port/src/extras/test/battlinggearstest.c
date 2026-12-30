/* Made-up Battling programs and startup bundles, with the disc and decoder
 * stubbed. No arena, image or game state needed. */
#include "battling_gears.h"
#include "files.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks;
#include "test/check.h"

enum { DEFINITIONS = 2048 - 4 - 49 * 0x20 };
struct XgDisc {
    const char* region;
    uint8_t program[0x23000], bundle[DEFINITIONS + 49 * 0x20];
    int programSize, bundleSize;
};

const char* xgDiscRegion(const XgDisc* d) {
    return d->region;
}

/* A packed file is a four-byte tag followed by its contents. The bundle ends exactly
 * on a sector boundary so there is no decoder padding there. */
uint8_t* xgDiscReadFile(XgDisc* d, int dir, int file, int cap, int* size) {
    int program = dir == 1 && file == 0xD;
    if (!program && !(dir == 0x30 && file == 3)) return NULL;
    int n = program ? d->programSize : d->bundleSize;
    if (!n) return NULL;
    *size = n + 4;
    if (cap > 0 && *size > cap) return NULL;
    uint8_t* data = calloc(1, (size_t)((*size + 2047) & ~2047));
    if (data) {
        data[0] = 1;
        memcpy(data + 4, program ? d->program : d->bundle, (size_t)n);
    }
    return data;
}

uint8_t* xgLzssDecompress(const uint8_t* data, int size, int* outSize) {
    if (size < 5 || data[0] != 1) return NULL;
    *outSize = size - 4;
    uint8_t* out = malloc((size_t)*outSize);
    if (out) memcpy(out, data + 4, (size_t)*outSize);
    return out;
}

uint8_t* xgLzssDecompressIn(const uint8_t* data, int size, int room, int* outSize) {
    if (room != ((size + 2047) & ~2047) - size) return NULL;
    return xgLzssDecompress(data, size, outSize);
}

static void put32(uint8_t* p, uint32_t n) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(n >> (8 * i));
}

static int roster(const char* region, uint32_t base, uint32_t table) {
    XgDisc disc = {0};
    XgBattlingGear gears[49];
    disc.region = region;
    disc.programSize = (int)(table - base) + 49 * 12;
    disc.bundleSize = sizeof disc.bundle;
    uint8_t* entries = disc.program + (table - base);
    put32(disc.bundle + 8, DEFINITIONS);
    for (int id = 0; id < 49; id++) {
        /* Put the names in reverse order to distinguish the id from the row. */
        uint8_t* entry = entries + (48 - id) * 12;
        uint32_t at = 64 * (uint32_t)id;
        put32(entry, (uint32_t)id);
        put32(entry + 4, base + at);
        put32(entry + 8, base + at + 24);
        snprintf((char*)disc.program + at, 24, "unit_%d", id);
        snprintf((char*)disc.program + at + 24, 40, "%s Test %d", region, id);
        int unlock = id == 22 ? 999 : id < 5 ? 0 : id < 10 ? 186 : 350;
        uint8_t* def = disc.bundle + DEFINITIONS + id * 0x20;
        def[4] = (uint8_t)unlock;
        def[5] = (uint8_t)(unlock >> 8);
        def[6] = 1;
    }
    CHECK(xgBattlingGears(&disc, gears) == 49);
    for (int i = 0; i < 49; i++) {
        char expected[32];
        snprintf(expected, sizeof expected, "%s Test %d", region, i);
        CHECK(!strcmp(gears[i].name, expected));
        snprintf(expected, sizeof expected, "unit_%d", i);
        CHECK(!strcmp(gears[i].model, expected));
        CHECK(gears[i].unlock == (i == 22 ? 999 : i < 5 ? 0 : i < 10 ? 186 : 350));
        CHECK(xgBattlingGearOpen(&gears[i], 0, 0) == (i < 5));
        CHECK(xgBattlingGearOpen(&gears[i], 186, 0) == (i < 10));
        CHECK(xgBattlingGearOpen(&gears[i], 350, 0) == (i != 22));
        CHECK(xgBattlingGearOpen(&gears[i], 1000, 0) == (i != 22));
        CHECK(xgBattlingGearOpen(&gears[i], 0, 1) == 1);
    }

    /* Neither a partial string nor the bytes after the file can finish a name. */
    put32(entries + 8, base - 1);
    put32(entries + 12 + 4, base + (uint32_t)disc.programSize + 3);
    put32(entries + 24 + 8, UINT32_MAX);
    disc.program[45 * 64 + 25] = 0x1F;
    disc.program[44 * 64 + 1] = 0x80;
    memset(disc.program + 43 * 64 + 24, 'x', 24);
    memset(disc.program + 42 * 64, 'y', 16);
    memset(disc.program + 41 * 64 + 24, 'z', 23);
    memset(disc.program + 41 * 64, 'w', 15);
    put32(entries + 8 * 12 + 8, base + (uint32_t)disc.programSize);
    memcpy(disc.program + disc.programSize, "abc", 3);
    disc.programSize += 3;
    CHECK(xgBattlingGears(&disc, gears) == 49);
    CHECK(!gears[48].name[0] && !strcmp(gears[48].model, "unit_48"));
    CHECK(!gears[47].model[0] && gears[47].name[0]);
    CHECK(!gears[46].name[0]);
    CHECK(!gears[45].name[0] && !gears[44].model[0]);
    CHECK(!gears[43].name[0] && !gears[42].model[0]);
    CHECK(strlen(gears[41].name) == 23 && strlen(gears[41].model) == 15);
    CHECK(!gears[40].name[0] && !strcmp(gears[40].model, "unit_40"));

    disc.programSize -= 4; /* the last table entry is one byte short */
    CHECK(xgBattlingGears(&disc, gears) == 0);
    disc.programSize++;
    disc.bundleSize--;
    CHECK(xgBattlingGears(&disc, gears) == 0);
    disc.bundleSize++;
    put32(disc.bundle + 8, (uint32_t)disc.bundleSize + 1);
    CHECK(xgBattlingGears(&disc, gears) == 0);
    put32(disc.bundle + 8, UINT32_MAX);
    CHECK(xgBattlingGears(&disc, gears) == 0);
    disc.bundleSize = 11;
    CHECK(xgBattlingGears(&disc, gears) == 0);
    disc.bundleSize = 0;
    CHECK(xgBattlingGears(&disc, gears) == 0);
    memset(gears, 0, sizeof gears);
    CHECK(xgBattlingGearNames(&disc, gears) == 49);
    CHECK(!strcmp(gears[0].model, "unit_0") && gears[0].name[0]);
    disc.programSize = 0;
    CHECK(xgBattlingGearNames(&disc, gears) == 0);
    return 0;
}

int main(void) {
    if (roster("US", 0x8006FAF0, 0x80091964) || roster("JP", 0x8006F180, 0x80090FA0)) return 1;
    printf("Battling Gears: %d checks passed\n", checks);
    return 0;
}
