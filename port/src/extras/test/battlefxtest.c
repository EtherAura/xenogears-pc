#include "battlefx_decode.h"
#include <stdio.h>
#include <string.h>
#include <limits.h>
static int checks;
#include "test/check.h"
static void u32(uint8_t* p, unsigned n) {
    p[0] = n;
    p[1] = n >> 8;
    p[2] = n >> 16;
    p[3] = n >> 24;
}
int main(void) {
    uint8_t data[128] = {0};
    u32(data, 3);
    u32(data + 4, 16);
    u32(data + 8, 32);
    u32(data + 12, 64);
    data[16] = 1;
    data[32] = 1;
    data[64] = 1;
    CHECK(xgBattleFxBundle(data, 100));
    CHECK(!xgBattleFxBundle(data, 99)); /* incomplete palette */
    data[16] = 0; CHECK(!xgBattleFxBundle(data, 100)); /* zero animations */
    data[16] = 1;
    data[64] = 0;
    CHECK(xgBattleFxBundle(data, 68)); /* pre-baked bank's external CLUT */
    data[64] = 1;
    u32(data + 12, 0); data[32] = 0; data[33] = 0x80;
    CHECK(xgBattleFxBundle(data, 68)); /* palette-free root controller */
    data[32] = 1; CHECK(!xgBattleFxBundle(data, 68)); /* root frames require their table */
    data[32] = 0; data[33] = 0; CHECK(!xgBattleFxBundle(data, 68)); /* only pre-baked roots */
    data[32] = 1;
    CHECK(!xgBattleFxBundle(NULL, 100));
    u32(data + 12, 0xFFFFFFFEu);
    CHECK(!xgBattleFxBundle(data, 100)); /* overflow */
    u32(data + 12, 64);
    data[16] = 63;
    CHECK(!xgBattleFxBundle(data, 100)); /* truncated animation table */
    data[16] = 1;
    data[32] = 511 & 255;
    data[33] = 1;
    CHECK(!xgBattleFxBundle(data, 100));
    /* Palette-free bank with a fourth member: the frame table at f is
     * bounded by the nearest member past f. */
    memset(data, 0, sizeof(data));
    u32(data, 4);
    u32(data + 4, 20);
    u32(data + 8, 32);
    u32(data + 12, 0);
    data[20] = 1;
    data[32] = 0; data[33] = 0x80;
    u32(data + 16, 34);
    CHECK(!xgBattleFxBundle(data, 68)); /* member at 34 cuts the frame word */
    u32(data + 16, 36);
    CHECK(xgBattleFxBundle(data, 68)); /* member right after the frame word */
    u32(data + 16, 0);
    CHECK(xgBattleFxBundle(data, 68)); /* offset 0 is not past f: ignored */
    u32(data + 16, 32);
    CHECK(xgBattleFxBundle(data, 68)); /* offset f itself: ignored */
    CHECK(xgBattleFxBundle(data, 36)); /* bounded by the size alone */
    {
        /* Member-count and colour limits need more room than the fixture. */
        static uint8_t big[4096];
        memset(big, 0, sizeof(big));
        u32(big, 64);
        u32(big + 4, 272);
        u32(big + 8, 288);
        u32(big + 12, 320);
        big[272] = 1;
        big[288] = 1;
        CHECK(xgBattleFxBundle(big, 400)); /* 64 members: the most allowed */
        u32(big, 65);
        CHECK(!xgBattleFxBundle(big, 400)); /* 65 members */
        memset(big, 0, sizeof(big));
        u32(big, 3);
        u32(big + 4, 16);
        u32(big + 8, 32);
        u32(big + 12, 64);
        big[16] = 1;
        big[32] = 1;
        big[64] = 64; /* 1024 colours, one palette: 2048 bytes after the header */
        CHECK(xgBattleFxBundle(big, 2116));
        CHECK(!xgBattleFxBundle(big, 2115)); /* palette one byte short */
        big[64] = 65; /* 1040 colours: one palette fits, the limit rejects */
        CHECK(!xgBattleFxBundle(big, 2148));
    }
    memset(data, 0, sizeof(data));
    data[0] = 0xC3;
    data[1] = 5;
    CHECK(xgBattleFxCommandSafe(data, 2, 0)); /* line renderer, no operands */
    CHECK(!xgBattleFxCommandSafe(data, 1, 0));
    data[1] = 0x0D;
    CHECK(!xgBattleFxCommandSafe(data, 2, 0)); /* rotation needs a byte */
    data[0] = 0xEC;
    CHECK(xgBattleFxCommandSafe(data, 3, 0));
    data[1] = 0x46;
    CHECK(xgBattleFxCommandSafe(data, 3, 0)); /* owned animated model selector */
    CHECK(!xgBattleFxCommandSafe(data, 2, 0));
    data[1] = 0x47;
    CHECK(xgBattleFxCommandSafe(data, 3, 0)); /* owned model clip selector */
    data[0] = 0xC3; data[1] = 0x50;
    CHECK(xgBattleFxCommandSafe(data, 2, 0)); /* native model event synchronisation */
    data[1] = 0x51;
    CHECK(xgBattleFxCommandSafe(data, 2, 0)); /* release owned model */
    data[0] = 0xEC; data[1] = 0x0D;
    data[0] = 0xE8;
    CHECK(xgBattleFxCommandSafe(data, 3, 0)); /* bounded at runtime after resolving the parameter */
    data[1] = 5;
    CHECK(xgBattleFxCommandSafe(data, 3, 0));
    data[0] = 0xF9;
    data[1] = 0x19;
    data[2] = 6; /* payload at 8 */
    CHECK(xgBattleFxCommandSafe(data, 14, 0));
    CHECK(!xgBattleFxCommandSafe(data, 13, 0));
    data[2] = 0xFC;
    data[3] = 0xFF;
    CHECK(!xgBattleFxCommandSafe(data, 14, 0)); /* before region */
    data[2] = 0xFE;
    CHECK(xgBattleFxCommandSafe(data, 14, 0)); /* payload at zero */
    data[1] = 0x18;
    CHECK(xgBattleFxCommandSafe(data, 14, 0)); /* owned screen capture */
    data[1] = 0x3B;
    CHECK(!xgBattleFxCommandSafe(data, 14, 0)); /* retail wobble's invalid parent path */
    data[1] = 0x24;
    CHECK(xgBattleFxCommandSafe(data, 14, 0)); /* owned tiled helper overlay */
    data[1] = 0x27; data[2] = data[3] = 0xFF;
    CHECK(xgBattleFxCommandSafe(data, 4, 0)); /* CLUT deltas are literal bytes */
    data[0] = 0xEC; CHECK(!xgBattleFxCommandSafe(data, 3, 0)); /* needs both deltas */
    data[0] = 0xF9;
    CHECK(!xgBattleFxCommandSafe(data, 14, -1));
    CHECK(!xgBattleFxCommandSafe(data, 14, 14));
    CHECK(!xgBattleFxCommandSafe(data, INT_MIN, 0));
    /* Relative jumps: 16-bit little-endian offset at data[1..2]. */
    data[0] = 0xCA; data[1] = 4; data[2] = 0;
    CHECK(xgBattleFxCommandSafe(data, 10, 0)); /* target 5 leaves the five bytes CA reads */
    data[1] = 5;
    CHECK(!xgBattleFxCommandSafe(data, 10, 0)); /* target 6 is short */
    data[1] = data[2] = 0xFF;
    CHECK(xgBattleFxCommandSafe(data, 10, 0)); /* -1: target at zero */
    data[1] = 0xFE;
    CHECK(!xgBattleFxCommandSafe(data, 10, 0)); /* -2: before the script */
    CHECK(!xgBattleFxCommandSafe(data, 2, 0)); /* no room for the offset */
    data[0] = 0xCB; data[1] = 5; data[2] = 0;
    CHECK(xgBattleFxCommandSafe(data, 10, 0)); /* target 6 leaves four bytes */
    data[1] = 6;
    CHECK(!xgBattleFxCommandSafe(data, 10, 0));
    data[0] = 0xFB; data[1] = 9;
    CHECK(xgBattleFxCommandSafe(data, 10, 0)); /* target relative to the opcode */
    data[1] = 10;
    CHECK(!xgBattleFxCommandSafe(data, 10, 0)); /* past the end */
    data[1] = data[2] = 0xFF;
    CHECK(!xgBattleFxCommandSafe(data, 10, 0)); /* before the script */
    data[1] = 1; data[2] = 0;
    CHECK(!xgBattleFxCommandSafe(data, 3, 0)); /* FB needs four bytes */
    memset(data, 0, sizeof(data));
    data[0] = 0xF3; data[1] = 3; /* model starts at 4 */
    u32(data + 12, 1); /* one sub-buffer, starting at 16 */
    u32(data + 16, 44); u32(data + 20, 3); /* three vertices at 60 */
    u32(data + 24, 68); u32(data + 32, 28); u32(data + 36, 1);
    data[44] = 4; data[45] = 3; data[46] = 1; data[47] = 0x20;
    data[54] = 1; data[56] = 2;
    CHECK(xgBattleFxModelSafe(data, 84, 0));
    CHECK(!xgBattleFxModelSafe(data, 83, 0)); /* missing vertex */
    data[56] = 3; CHECK(!xgBattleFxModelSafe(data, 84, 0)); /* invalid index */
    data[56] = 2; data[45] = 0; CHECK(!xgBattleFxModelSafe(data, 84, 0)); /* truncated packet */
    data[45] = 3; data[44] = 12; CHECK(!xgBattleFxModelSafe(data, 84, 0)); /* packet/primitive mismatch */
    data[44] = 4;
    /* Lit triangle: vertex indices at packet 10,12,14, normal index at 8;
     * normals start at 84, eight bytes each. */
    data[46] = 0; data[54] = 0; data[56] = 1; data[58] = 2;
    data[52] = 0; data[53] = 0;
    CHECK(xgBattleFxModelSafe(data, 92, 0)); /* normal 0 ends at 92 */
    CHECK(!xgBattleFxModelSafe(data, 91, 0)); /* normal 0 one byte short */
    data[52] = 1;
    CHECK(!xgBattleFxModelSafe(data, 92, 0)); /* normal 1 past the end */
    CHECK(!xgBattleFxModelSafe(data, 99, 0)); /* normal 1 one byte short */
    CHECK(xgBattleFxModelSafe(data, 100, 0)); /* normal 1 ends at 100 */
    data[52] = 0; data[46] = 1; data[54] = 1; data[56] = 2; data[58] = 0;
    CHECK(xgBattleFxModelSafe(data, 84, 0)); /* back to the unlit fixture */
    u32(data + 4 + 4, 1); CHECK(!xgBattleFxModelSafe(data, 84, 0)); /* host pointers unsupported */
    data[1] = data[2] = data[3] = 0; CHECK(xgBattleFxModelSafe(data, 4, 0)); /* release */
    CHECK(!xgBattleFxModelSafe(NULL, 4, 0));
    CHECK(!xgBattleFxModelSafe(data, 4, -1));
    CHECK(!xgBattleFxModelSafe(data, INT_MIN, 0));
    printf("Battle FX bounds: %d checks passed\n", checks);
    return 0;
}
