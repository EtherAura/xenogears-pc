/* The sound file readers (files.c): xgWdsPresets' count bounds, xgSedsEffects and xgSmdsName on synthetic headers. */
#include "extras/files.h"
#include "extras/sandbox.h"
#include "common.h"
#include "main/memory.h"
#include "pc_convert.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* files.c's decoders run game code in a sandbox; the sound readers must not reach them. */
void decompress(void* src, void* dst) { (void)src; (void)dst; abort(); }
void** pcRelocTable(u32* data) { (void)data; abort(); }
XgSandbox* xgSandboxCreate(const char* const* modules, size_t heapBytes) { (void)modules; (void)heapBytes; abort(); }
void xgSandboxReset(XgSandbox* sb, int clearVram) { (void)sb; (void)clearVram; abort(); }
void xgSandboxEnter(XgSandbox* sb) { (void)sb; abort(); }
void xgSandboxLeave(XgSandbox* sb) { (void)sb; abort(); }
void* xgSandboxCopy(const void* data, size_t size) { (void)data; (void)size; abort(); }
void* xgSandboxAlloc(size_t size) { (void)size; abort(); }

static int checks;
static void check(int yes, const char* name) { ++checks; if (!yes) { fprintf(stderr, "FAIL: %s\n", name); exit(1); } }
static void put16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

int main(void) {
    uint8_t d[0x50];
    char name[8];

    /* (a) wds: a 0x30-byte header whose last preset index would overflow an int count or size. */
    static const uint32_t huge[3] = {0x0FFFFFFFu, 0x7FFFFFFFu, 0xFFFFFFFFu};
    for (int i = 0; i < 3; i++) {
        memset(d, 0, sizeof(d));
        memcpy(d, "wds ", 4);
        put32(d + 0x1C, huge[i]);
        char what[48];
        snprintf(what, sizeof(what), "(a) wds last index 0x%08X refused", (unsigned)huge[i]);
        check(xgWdsPresets(d, 0x30) == 0, what);
    }

    /* (b) wds: two presets fit in 0x50 bytes, not in 0x4F. */
    memset(d, 0, sizeof(d));
    memcpy(d, "wds ", 4);
    put32(d + 0x1C, 1);
    check(xgWdsPresets(d, 0x50) == 2, "(b) wds two presets in 0x50 bytes");
    check(xgWdsPresets(d, 0x4F) == 0, "(b) wds two presets refused in 0x4F bytes");

    /* (c) seds: one effect fits a 0x24-byte file and gives its bank; two do not. */
    memset(d, 0, sizeof(d));
    memcpy(d, "seds", 4);
    put16(d + 0x12, 1);
    put16(d + 0x16, 7);
    int bank = -1;
    check(xgSedsEffects(d, 0x24, &bank) == 1 && bank == 7, "(c) seds one effect, bank 7");
    put16(d + 0x12, 2);
    check(xgSedsEffects(d, 0x24, &bank) == 0, "(c) seds two effects refused in 0x24 bytes");

    /* (d) smds: the name stops at a control byte, and at the output's size. */
    memset(d, 0, sizeof(d));
    memcpy(d, "smds", 4);
    put16(d + 0x1E, 0x20);
    memcpy(d + 0x20, "ab\x01", 3);
    check(strcmp(xgSmdsName(d, 0x24, name, (int)sizeof(name)), "ab") == 0, "(d) smds name \"ab\"");
    check(strcmp(xgSmdsName(d, 0x24, name, 2), "a") == 0, "(d) smds name cut to \"a\"");

    printf("sound files: %d checks passed\n", checks);
    return 0;
}
