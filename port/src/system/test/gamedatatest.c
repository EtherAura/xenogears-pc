/*
 * gamedata.c on a modified disc (xg-mrj.4.9), on synthetic raw images with no game data: one overlay the port
 * copies data from ("ovl", file 1 of directory 0: two 1 KB code blocks, then data) and one it only compares
 * ("fx", file 2: one code block). The test gives the tables tools/pc_link.py and tools/modsig.py write for a
 * build: the copy lists, their hashes and the code fingerprints.
 *
 *   the release                    loads, nothing reported
 *   a copied byte changed          loads the disc's byte; data reported
 *   a code byte changed            loads; code reported (1 of 2 blocks), the notice names the part
 *   bytes added at the end         loads; grown reported
 *   the file shorter               refused, naming the module
 *   data and most code changed     refused (laid out anew), naming the module
 *   the compared-only module       its code change reported; its shorter file reported, never refused
 */
#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cd/cd_internal.h"
#include "pc_perfectworks.h"
#include "system/gamedata.h"
#include "system/modsig.h"
#include "system/perfectworks.h"

static int checks;
#include "test/check.h"

/* What a build's generated tables hold (gamedata.c declares the same structs). */
typedef struct {
    void* dst;
    unsigned int src;
    unsigned int size;
} XgDataCopy;
typedef struct {
    const char* name;
    int dir, file, lzss;
    unsigned int size;
    unsigned long long hash;
    const XgDataCopy* copies;
    int count;
} PortModuleData;
typedef struct {
    const XgDataCopy* copies;
    const int* count;
    const unsigned long long* hash;
} PortSrcData;

enum { OVL_LBA = 45, OVL_SIZE = 3072, FX_LBA = 47, FX_SIZE = 1024, COPY_AT = 2048 + 16, COPY_SIZE = 16 };

static uint8_t copied[COPY_SIZE];
static const XgDataCopy ovlCopies[] = {{copied, COPY_AT, COPY_SIZE}};
static const int noSrc = 0;
static const unsigned long long emptyHash = 0xCBF29CE484222325ull;
/* Not const here (gamedata.c reads it as const): the release's hash is filled in by main. */
PortModuleData portModuleData[] = {
    {"ovl", 0, 1, 0, OVL_SIZE, 0, ovlCopies, 1},
    {"fx", 0, 2, 0, FX_SIZE, 0xCBF29CE484222325ull, NULL, 0},
};
const int portModuleCount = 2;
const PortSrcData portSrcData[] = {{NULL, &noSrc, &emptyHash}, {NULL, &noSrc, &emptyHash}};
const char portDataRegion[] = "US";

static const ModSigRange ovlRanges[] = {{0, 2048}};
static const ModSigRange fxRanges[] = {{0, 1024}};
static unsigned int ovlBlocks[2], fxBlocks[1];
const ModSig modSig[] = {
    {"ovl", OVL_SIZE, ovlRanges, 1, ovlBlocks, 2},
    {"fx", FX_SIZE, fxRanges, 1, fxBlocks, 1},
};
const int modSigCount = 2;

static uint8_t image[80 * 2352];
static uint8_t* sector(int i) {
    return image + i * 2352 + 24;
}
static void put32(uint8_t* p, unsigned n) {
    for (int i = 0; i < 4; i++)
        p[i] = (uint8_t)(n >> (8 * i));
}
static uint64_t fnv(const uint8_t* p, size_t n) {
    uint64_t h = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < n; i++)
        h = (h ^ p[i]) * 0x100000001B3ull;
    return h;
}
static uint8_t* ovl(void) {
    return sector(OVL_LBA);
}
static uint8_t* fx(void) {
    return sector(FX_LBA);
}
/* The release: a US Disc 1 whose directory 0 holds the two modules (sectors 45-46 and 47). */
static void release(void) {
    memset(image, 0, sizeof image);
    for (int i = 0; i < 80; i++)
        image[i * 2352 + 15] = 2;
    memcpy(sector(23), "DS01_XENOGEARS", 14);
    uint8_t* p = sector(16);
    p[0] = 1;
    memcpy(p + 1, "CD001", 5);
    put32(p + 158, 44);
    put32(p + 166, 2048);
    p = sector(44);
    p[0] = 46;
    put32(p + 2, 43);
    put32(p + 10, 100);
    p[32] = 12;
    memcpy(p + 33, "SYSTEM.CNF;1", 12);
    snprintf((char*)sector(43), 2048, "BOOT = cdrom:\\SLUS_006.64;1\r\n");
    p = sector(24);
    p[0] = OVL_LBA;
    put32(p + 3, OVL_SIZE);
    p[7] = FX_LBA;
    put32(p + 10, FX_SIZE);
    memset(p + 14, 255, 3);
    p = sector(40);
    memset(p, 255, 120);
    p[0] = 1;
    p[1] = 0;
    p[120] = 1;
    /* The modules' bytes: OVL_SIZE spans sectors 45 and 46 (user data is not contiguous in a raw image). */
    for (int i = 0; i < 2048; i++) {
        sector(OVL_LBA)[i] = (uint8_t)(i * 7 + 1);
        sector(OVL_LBA + 1)[i] = (uint8_t)(i * 13 + 5);
        sector(FX_LBA)[i] = (uint8_t)(i * 3 + 9);
    }
}
/* Byte `at` of the overlay's file. */
static uint8_t* ovlByte(unsigned at) {
    return at < 2048 ? ovl() + at : sector(OVL_LBA + 1) + at - 2048;
}
static void setSize(int entry, unsigned size) {
    put32(sector(24) + entry * 7 + 3, size);
}
static int save(const char* path) {
    FILE* f = fopen(path, "wb");
    if (!f)
        return 0;
    int ok = fwrite(image, 1, sizeof image, f) == sizeof image;
    return fclose(f) == 0 && ok;
}

static const unsigned char* noModuleBytes(const char* module, int dir, int file, unsigned* size, void* ctx) {
    (void)module;
    (void)dir;
    (void)file;
    (void)ctx;
    *size = 0;
    return NULL;
}

static int checkPerfectWorksSettings(void) {
    perfectWorksDetect(noModuleBytes, NULL);
    CHECK(!gameplayModOnDisc());

    /* Prime both caches with the defaults before changing either preference. */
    CHECK(perfectWorksSetting());
    CHECK(!perfectWorksFixesSetting());

    perfectWorksSetFixes(1);
    CHECK(perfectWorksFixesSetting());
    CHECK(perfectWorksSetting());

    perfectWorksSetSetting(0);
    CHECK(!perfectWorksSetting());
    CHECK(perfectWorksFixesSetting());

    perfectWorksSetSetting(1);
    CHECK(perfectWorksSetting());
    CHECK(perfectWorksFixesSetting());
    CHECK(!pcPerfectWorks(PW_FAST_TEXT));
    CHECK(!pcPerfectWorksFixes());

    perfectWorksSetFixes(0);
    CHECK(!perfectWorksFixesSetting());
    CHECK(perfectWorksSetting());
    return 0;
}

int main(int argc, char** argv) {
    /* Keep settings in memory and ignore inherited Perfect Works overrides. */
    CHECK(SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_SETTINGS", "none", true));
    CHECK(SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "XG_PERFECT_WORKS"));
    CHECK(SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "XG_PERFECT_WORKS_FIXES"));

    const char* dir = argc > 1 ? argv[1] : "build/pc/gamedata-fixtures";
    CHECK(SDL_CreateDirectory(dir));
    char path[1024], why[512], text[700];
    snprintf(path, sizeof path, "%s/disc.bin", dir);

    /* The build's facts, from the release. */
    release();
    uint8_t retail[COPY_SIZE];
    memcpy(retail, ovlByte(COPY_AT), COPY_SIZE);
    portModuleData[0].hash = fnv(retail, COPY_SIZE);
    ovlBlocks[0] = (uint32_t)fnv(ovl(), 1024);
    ovlBlocks[1] = (uint32_t)fnv(ovl() + 1024, 1024);
    fxBlocks[0] = (uint32_t)fnv(fx(), 1024);

    CHECK(save(path) && portDataLoad(path, why, sizeof why));
    CHECK(portDataReport()->changes == 0 && !memcmp(copied, retail, COPY_SIZE));
    CHECK(!portDataNotice(text, sizeof text) && text[0] == '\0');

    /* A copied byte: the disc's is used. */
    release();
    *ovlByte(COPY_AT + 3) ^= 0x40;
    CHECK(save(path) && portDataLoad(path, why, sizeof why));
    CHECK(copied[3] == (retail[3] ^ 0x40));
    const PortDataReport* r = portDataReport();
    CHECK(r->changes == 1 && !strcmp(r->change[0].name, "ovl") && r->change[0].data && r->change[0].code == 0);
    CHECK(portDataNotice(text, sizeof text) && strstr(text, "This disc") && strstr(text, "data"));

    /* A code byte: loads, reported. */
    release();
    ovl()[1500] ^= 1;
    CHECK(save(path) && portDataLoad(path, why, sizeof why));
    r = portDataReport();
    CHECK(r->changes == 1 && !r->change[0].data && r->change[0].code == 1 && r->change[0].grown == 0);
    CHECK(!memcmp(copied, retail, COPY_SIZE));
    CHECK(portDataNotice(text, sizeof text) && strstr(text, "do not apply") && strstr(text, "ovl"));

    /* Bytes added at the end (a code cave): loads, reported. */
    release();
    setSize(0, OVL_SIZE + 8);
    CHECK(save(path) && portDataLoad(path, why, sizeof why));
    r = portDataReport();
    CHECK(r->changes == 1 && r->change[0].grown == 8 && r->change[0].code == 0 && !r->change[0].data);

    /* Shorter than the release's: refused, naming it; the last load's data and report stay. */
    release();
    setSize(0, OVL_SIZE - 4);
    CHECK(save(path) && !portDataLoad(path, why, sizeof why) && strstr(why, "ovl") && strstr(why, "laid out anew"));
    CHECK(portDataReport()->changes == 1 && portDataReport()->change[0].grown == 8);

    /* Data and most of the code changed: laid out anew, refused. */
    release();
    *ovlByte(COPY_AT) ^= 1;
    ovl()[10] ^= 1;
    ovl()[1100] ^= 1;
    CHECK(save(path) && !portDataLoad(path, why, sizeof why) && strstr(why, "ovl") && strstr(why, "most of its code"));
    /* Most of the code but none of the copied data: the data is where the release has it, so it loads. */
    release();
    ovl()[10] ^= 1;
    ovl()[1100] ^= 1;
    CHECK(save(path) && portDataLoad(path, why, sizeof why) && portDataReport()->change[0].code == 2);

    /* The module the port only compares: a change is reported, a shorter file never refuses. */
    release();
    fx()[5] ^= 2;
    CHECK(save(path) && portDataLoad(path, why, sizeof why));
    r = portDataReport();
    CHECK(r->changes == 1 && !strcmp(r->change[0].name, "fx") && r->change[0].code == 1);
    release();
    setSize(1, FX_SIZE - 16);
    CHECK(save(path) && portDataLoad(path, why, sizeof why));
    r = portDataReport();
    CHECK(r->changes == 1 && !strcmp(r->change[0].name, "fx") && r->change[0].code == -1);

    /* portDataCheck checks without filling. */
    release();
    *ovlByte(COPY_AT + 1) ^= 0x10;
    memcpy(copied, retail, COPY_SIZE);
    CHECK(save(path) && portDataCheck(path, why, sizeof why) && !memcmp(copied, retail, COPY_SIZE));

    /* Compare the running program with the disc's version, without applying it. */
    uint32_t bytes;
    uint8_t* module = portDataReadModule(path, "ovl", &bytes);
    CHECK(module && bytes == OVL_SIZE);
    CHECK(!memcmp(module, ovl(), 2048) && !memcmp(module + 2048, sector(OVL_LBA + 1), OVL_SIZE - 2048));
    CHECK(!memcmp(copied, retail, COPY_SIZE));
    free(module);
    CHECK(!portDataReadModule(path, "unknown", &bytes) && bytes == 0);
    setSize(0, 0);
    CHECK(save(path) && !portDataReadModule(path, "ovl", &bytes));

    if (checkPerfectWorksSettings())
        return 1;

    printf("Game data on modified discs: %d checks passed\n", checks);
    return 0;
}
