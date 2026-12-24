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
static void u16(uint8_t* p, unsigned n) {
    p[0] = n;
    p[1] = n >> 8;
}
/* A model of one lit packet, at 44: normals from 80, four vertices from 88
 * to 120. Corner k uses vertex k; colours, UVs and normal indices are 0. */
static uint8_t* litPacket(uint8_t* m, int type) {
    static const struct { uint8_t words, length, corner[4]; } t[8] = {
        [1] = {7, 5, {18, 20, 22}}, [3] = {9, 7, {22, 24, 26, 28}},
        [4] = {6, 6, {18, 22, 26}}, [5] = {9, 6, {18, 22, 26}},
        [6] = {8, 8, {22, 26, 30, 34}}, [7] = {12, 8, {22, 26, 30, 34}},
    };
    uint8_t* p = m + 44;
    memset(m, 0, 160);
    m[0] = 0xF3; m[1] = 3; /* model starts at 4 */
    u32(m + 12, 1);
    u32(m + 16, 72); u32(m + 20, 4); u32(m + 24, 64); u32(m + 32, 28); u32(m + 36, 1);
    p[0] = t[type].words; p[1] = t[type].length; p[3] = 0x20 | type << 2;
    for (int k = 0; k < ((type & 2) ? 4 : 3); k++) u16(p + t[type].corner[k], k);
    return p;
}
/* A 64-byte ability with one animation, its header at 20 and its code at 26:
 * the n bytes given. With model, EC 46 07 80 (ask for model 7, end) at 46. */
static void ability(uint8_t* d, const uint8_t* code, int n, int model) {
    static const uint8_t ask[4] = {0xEC, 0x46, 7, 0x80};
    memset(d, 0, 64);
    u32(d + 4, 16);
    u16(d + 16, 1); u16(d + 18, 4); u16(d + 22, 4);
    memcpy(d + 26, code, n);
    if (model) memcpy(d + 46, ask, sizeof(ask));
}
/* The walk finds the model id and no other, or none for -1: the count and
 * every entry of used, which starts out dirty. */
static int asksFor(const uint8_t* d, int size, int id) {
    uint8_t lengths[128], used[256];
    for (int op = 0x80; op < 0x100; op++) lengths[op - 0x80] = op < 0xA0 ? 1 : op < 0xC8 ? 2 : op < 0xF1 ? 3 : 4;
    memset(used, 0xFF, sizeof(used));
    if (xgBattleFxModelIds(d, size, lengths, used) != (id >= 0)) return 0;
    for (int k = 0; k < 256; k++) if (used[k] != (k == id)) return 0;
    return 1;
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
    {
        /* Rejects: each case starts from a zeroed 16-byte buffer. */
        static uint8_t c[16];
        memset(c, 0, sizeof(c));
        c[0] = 0x80; c[1] = 0x05;
        CHECK(!xgBattleFxCommandSafe(c, 2, 0)); /* opcode outside the chain */
        memset(c, 0, sizeof(c));
        c[0] = 0xF9; c[1] = 0x01;
        CHECK(!xgBattleFxCommandSafe(c, 4, 0)); /* id outside the switch */
        memset(c, 0, sizeof(c));
        c[0] = 0xEC; c[1] = 0x19;
        CHECK(!xgBattleFxCommandSafe(c, 3, 0)); /* relative payload, one argument byte */
        memset(c, 0, sizeof(c));
        c[0] = 0xC3; c[1] = 0x2D;
        CHECK(!xgBattleFxCommandSafe(c, 2, 0)); /* relative payload, no argument bytes */
        memset(c, 0, sizeof(c));
        c[0] = 0xF9; c[1] = 0x2D; c[2] = 4;
        CHECK(xgBattleFxCommandSafe(c, 12, 0)); /* payload at 6 leaves six bytes */
        CHECK(!xgBattleFxCommandSafe(c, 11, 0)); /* payload at 6 leaves five */
    }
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
    u32(data + 12, 0); CHECK(!xgBattleFxModelSafe(data, 84, 0)); /* no sub-buffers */
    u32(data + 12, 256); CHECK(xgBattleFxModelSafe(data, 84, 0)); /* 256 sub-buffers allowed */
    u32(data + 12, 257); CHECK(!xgBattleFxModelSafe(data, 84, 0)); /* too many sub-buffers */
    u32(data + 12, 1);
    u32(data + 20, 0); CHECK(!xgBattleFxModelSafe(data, 84, 0)); /* no vertices */
    u32(data + 20, 3);
    u32(data + 36, 8193); CHECK(!xgBattleFxModelSafe(data, 84, 0)); /* too many packets */
    u32(data + 36, 1);
    data[47] = 0x40; CHECK(!xgBattleFxModelSafe(data, 84, 0)); /* not a polygon packet */
    data[47] = 0x20;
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
    {
        /* Lit packets: only types 0 to 2 and 5 carry normals. */
        static uint8_t m[160];
        uint8_t* p;
        p = litPacket(m, 4); u16(p + 8, 0x8080); u16(p + 12, 0x8080);
        CHECK(xgBattleFxModelSafe(m, 120, 0)); /* corner colours */
        p = litPacket(m, 6); u16(p + 8, 0x8080); u16(p + 12, 0x8080); u16(p + 16, 0x8080);
        CHECK(xgBattleFxModelSafe(m, 120, 0)); /* corner colours */
        p = litPacket(m, 3); u16(p + 16, 0x40F8);
        CHECK(xgBattleFxModelSafe(m, 120, 0)); /* the fourth corner's UV */
        p = litPacket(m, 7); u16(p + 16, 0x40F8);
        CHECK(xgBattleFxModelSafe(m, 120, 0)); /* the fourth corner's UV */
        p = litPacket(m, 4); u16(p + 16, 4);
        CHECK(!xgBattleFxModelSafe(m, 120, 0)); /* first vertex past the end */
        CHECK(xgBattleFxModelSafe(m, 128, 0)); /* past the declared ones, inside the file */
        p = litPacket(m, 4); u16(p + 22, 4);
        CHECK(!xgBattleFxModelSafe(m, 120, 0)); /* second vertex not declared */
        p = litPacket(m, 5); u16(p + 20, 4);
        CHECK(xgBattleFxModelSafe(m, 120, 0)); /* second normal ends at 120 */
        p = litPacket(m, 5); u16(p + 20, 5);
        CHECK(!xgBattleFxModelSafe(m, 120, 0)); /* ... and is past the end */
        p = litPacket(m, 1); u16(p + 16, 4);
        CHECK(xgBattleFxModelSafe(m, 120, 0)); /* normal ends at 120 */
        p = litPacket(m, 1); u16(p + 16, 5);
        CHECK(!xgBattleFxModelSafe(m, 120, 0)); /* ... and is past the end */
    }
    {
        /* The sprite viewer's header: offsets near INT_MAX must not wrap
         * past the bounds (each leaves four bytes inside the bundle). */
        XgSpriteHeader h;
        static uint8_t hb[640];
        memset(hb, 0, sizeof(hb));
        u32(hb, 3); u32(hb + 4, 16); u32(hb + 8, 16); u32(hb + 12, 0);
        CHECK(xgSpriteHeaderRead(hb, 32, 0, -1, &h));
        CHECK(h.clutAt == 0 && h.colours == 0 && h.palettes == 1); /* native root: zero CLUT header */
        CHECK(!xgSpriteHeaderRead(NULL, 32, 0, -1, &h));
        CHECK(!xgSpriteHeaderRead(hb, 15, 0, -1, &h));
        u32(hb + 4, 0x7FFFFFFEu); CHECK(!xgSpriteHeaderRead(hb, 32, 0, -1, &h));
        u32(hb + 4, 0x80000000u); CHECK(!xgSpriteHeaderRead(hb, 32, 0, -1, &h));
        u32(hb + 4, 15); CHECK(!xgSpriteHeaderRead(hb, 32, 0, -1, &h)); /* inside the member table */
        u32(hb + 4, 16);
        u32(hb + 8, 0x7FFFFFFDu); CHECK(!xgSpriteHeaderRead(hb, 32, 0, -1, &h));
        u32(hb + 8, 16);
        u32(hb + 12, 0x7FFFFFFFu); CHECK(!xgSpriteHeaderRead(hb, 32, 0, -1, &h));
        u32(hb + 12, 8); CHECK(!xgSpriteHeaderRead(hb, 32, 0, -1, &h)); /* non-zero, inside the member table */
        u32(hb + 12, 28); CHECK(xgSpriteHeaderRead(hb, 32, 0, -1, &h)); /* CLUT header ends at 32 */
        u32(hb + 12, 29); CHECK(!xgSpriteHeaderRead(hb, 32, 0, -1, &h));
        u32(hb + 12, 0);
        u32(hb, 17);
        CHECK(!xgSpriteHeaderRead(hb, 32, 0, -1, &h));
        CHECK(xgSpriteHeaderRead(hb, 32, 1, -1, &h)); /* native effects: up to 64 members */
        u32(hb, 65);
        CHECK(!xgSpriteHeaderRead(hb, 32, 1, -1, &h));
        /* Palettes: CLUT header at 24, its table from 28; the byte count is
         * 64-bit, so a huge header clamps instead of wrapping. */
        memset(hb, 0, sizeof(hb));
        u32(hb, 3); u32(hb + 4, 16); u32(hb + 8, 20); u32(hb + 12, 24);
        hb[16] = 0xC5;              /* 5 animations (low 6 bits) */
        hb[20] = 3; hb[21] = 0x80;  /* 3 frames, pre-baked */
        hb[24] = hb[25] = hb[26] = hb[27] = 0xFF; /* rows 0xFFFF, palettes - 1 0xFFFF */
        CHECK(xgSpriteHeaderRead(hb, 48, 0, -1, &h));
        CHECK(h.anims == 5 && h.frames == 3 && h.prebaked == 1);
        CHECK(h.colours == 1048560 && h.palettes == 1); /* the 32-bit product wrapped and kept 65536 */
        hb[24] = 1; hb[25] = hb[26] = hb[27] = 0; /* one row, one palette: 32 bytes */
        CHECK(xgSpriteHeaderRead(hb, 60, 0, -1, &h) && h.colours == 16 && h.palettes == 1);
        hb[26] = 1;
        CHECK(xgSpriteHeaderRead(hb, 92, 0, -1, &h) && h.palettes == 2);
        CHECK(xgSpriteHeaderRead(hb, 91, 0, -1, &h) && h.palettes == 1); /* second palette one byte short */
        hb[26] = 0;
        CHECK(xgSpriteHeaderRead(hb, 124, 0, -1, &h) && h.palettes == 1); /* no enemy sheet */
        CHECK(xgSpriteHeaderRead(hb, 124, 0, 2, &h) && h.palettes == 3); /* enemy slot's words fit */
        CHECK(xgSpriteHeaderRead(hb, 124, 0, 3, &h) && h.palettes == 1); /* slot 3 runs out */
        CHECK(xgSpriteHeaderRead(hb, 572, 0, 15, &h) && h.palettes == 16); /* room for 17 palettes */
        CHECK(xgSpriteHeaderRead(hb, 572, 0, 16, &h) && h.palettes == 1); /* slots stop at 15 */
        /* Animations: 63 declared, clamped to the entries that fit. */
        memset(hb, 0, sizeof(hb));
        u32(hb, 3); u32(hb + 4, 16); u32(hb + 8, 16); u32(hb + 12, 0);
        hb[16] = 0x3F;
        CHECK(xgSpriteHeaderRead(hb, 32, 0, -1, &h) && h.anims == 7);
        CHECK(xgSpriteHeaderRead(hb, 48, 0, -1, &h) && h.anims == 15);
        CHECK(xgSpriteHeaderRead(hb, 160, 0, -1, &h) && h.anims == 63); /* the table fits */
        u32(hb + 4, 28);
        hb[28] = 0x3F;
        CHECK(xgSpriteHeaderRead(hb, 32, 0, -1, &h) && h.anims == 1); /* a = size - 4: one entry */
    }
    {
        /* Animation table counts: low 6 bits, capped to the entries that fit. */
        static uint8_t t[48];
        memset(t, 0, sizeof(t));
        t[4] = 0x3F;
        CHECK(xgSpriteAnimTableCount(t, 48, 4) == 21); /* 63 declared, 21 entries fit */
        t[16] = 0x45;
        CHECK(xgSpriteAnimTableCount(t, 48, 16) == 5); /* fits: unchanged */
        CHECK(xgSpriteAnimTableCount(t, 26, 16) == 4);
        t[44] = 0x02;
        CHECK(xgSpriteAnimTableCount(t, 48, 44) == 1);
        t[46] = 0x3F;
        CHECK(xgSpriteAnimTableCount(t, 48, 46) == 0); /* header word ends the file */
        CHECK(xgSpriteAnimTableCount(t, 48, 47) == 0); /* header word cut */
        CHECK(xgSpriteAnimTableCount(t, 48, -1) == 0);
        CHECK(xgSpriteAnimTableCount(t, 48, 0x7FFFFFFF) == 0); /* at + 2 would overflow */
        CHECK(xgSpriteAnimTableCount(t, 48, 0x7FFFFFFE) == 0);
        CHECK(xgSpriteAnimTableCount(NULL, 48, 4) == 0);
        CHECK(xgSpriteAnimTableCount(t, 1, 0) == 0);
    }
    {
        /* The common effect bank: a u16 inside the file at the animations'
         * and at the frames' offset. */
        static uint8_t e[48];
        memset(e, 0, sizeof(e));
        u32(e, 3); u32(e + 4, 16); u32(e + 8, 20); u32(e + 12, 24);
        CHECK(xgSpriteEffectsBank(e, 48) == 1);
        CHECK(xgSpriteEffectsBank(e, 22) == 1); /* the frames' u16 ends the file */
        CHECK(xgSpriteEffectsBank(e, 21) == 0); /* ... and is cut */
        CHECK(xgSpriteEffectsBank(e, 15) == 0); /* no whole header */
        CHECK(xgSpriteEffectsBank(NULL, 48) == 0);
        u32(e + 4, 46); CHECK(xgSpriteEffectsBank(e, 48) == 1);
        u32(e + 4, 47); CHECK(xgSpriteEffectsBank(e, 48) == 0);
        u32(e + 4, 0x40000000u); CHECK(xgSpriteEffectsBank(e, 48) == 0); /* far past the file */
        u32(e + 4, 0xFFFFFFF0u); CHECK(xgSpriteEffectsBank(e, 48) == 0); /* negative when signed */
        u32(e + 4, 16);
        u32(e + 8, 46); CHECK(xgSpriteEffectsBank(e, 48) == 1);
        u32(e + 8, 47); CHECK(xgSpriteEffectsBank(e, 48) == 0);
        u32(e + 8, 0x7FFFFFF0u); CHECK(xgSpriteEffectsBank(e, 48) == 0);
        u32(e + 8, 20);
        u32(e + 12, 0xFFFFFFF0u); CHECK(xgSpriteEffectsBank(e, 48) == 1); /* the palette is never read */
    }
    {
        /* A frame's reads: the table at 4, frame 1's record at 12 with one
         * part. P is pre-baked, its tile at 24; Q has its tile at 28 and the
         * pixels from 32. */
        uint8_t P[64] = {0}, Q[64] = {0}, f[64];
        u16(P + 4, 0x8001); u16(P + 6, 8); u16(P + 16, 20); P[12] = 1;
        u16(Q + 4, 1); u16(Q + 6, 8); u16(Q + 18, 6); Q[12] = 1; Q[28] = 8; Q[29] = 2;
        CHECK(xgSpriteFrameSafe(P, 29, 4, 1) == 1); /* the tile's five bytes end the file */
        CHECK(xgSpriteFrameSafe(P, 28, 4, 1) == 0); /* ... and are cut */
        CHECK(xgSpriteFrameSafe(P, 29, 4, 0) == 1); /* the empty frame */
        CHECK(xgSpriteFrameSafe(P, 29, 4, 2) == 1); /* above the count: skipped */
        memcpy(f, P, sizeof(f)); f[24] = 16;
        CHECK(xgSpriteFrameSafe(f, 29, 4, 1) == 0); /* a second flag byte: six bytes */
        CHECK(xgSpriteFrameSafe(f, 30, 4, 1) == 1);
        memcpy(f, P, sizeof(f)); memset(f + 18, 0x80, 46);
        CHECK(xgSpriteFrameSafe(f, 64, 4, 1) == 0); /* control bytes to the end */
        memcpy(f, P, sizeof(f)); u16(f + 6, 0xFFF0);
        CHECK(xgSpriteFrameSafe(f, 64, 4, 1) == 0); /* the record far past the file */
        CHECK(xgSpriteFrameSafe(Q, 40, 4, 1) == 1); /* 4-bit: two words by two rows */
        CHECK(xgSpriteFrameSafe(Q, 39, 4, 1) == 0);
        memcpy(f, Q, sizeof(f)); f[30] = 1;
        CHECK(xgSpriteFrameSafe(f, 48, 4, 1) == 1); /* 8-bit: four words by two rows */
        CHECK(xgSpriteFrameSafe(f, 47, 4, 1) == 0);
        memcpy(f, Q, sizeof(f)); f[29] = 0;
        CHECK(xgSpriteFrameSafe(f, 32, 4, 1) == 1); /* no rows: no pixels */
    }
    {
        /* The models an ability asks for; room before it for a header there. */
        static uint8_t room[80];
        uint8_t* d = room + 16;
        static const uint8_t ask[] = {0xEC, 0x46, 5, 0x80}, names[] = {0xE3, 14, 0, 0x80},
                             before[] = {0xE0, 0xE1, 0xFF, 0xEC, 0x46, 5, 0x80}, spawns[] = {0xE0, 13, 0, 0x80},
                             jump[] = {0xE1, 20, 0}, branch[] = {0xFA, 0, 20, 0, 0x80}, self[] = {0xE1, 0, 0};
        ability(d, ask, sizeof(ask), 0);
        CHECK(asksFor(d, 64, 5));
        ability(d, ask, sizeof(ask), 0);
        CHECK(asksFor(d, 28, -1)); /* the id is cut */
        ability(d, names, sizeof(names), 1); d[40] = 0x80; d[42] = 4;
        CHECK(asksFor(d, 64, 7)); /* E3's header at 40, its code at 46 */
        ability(d, names, sizeof(names), 0); d[40] = 0xEC; d[41] = 0x46; d[42] = 9; d[51] = 0x80;
        CHECK(asksFor(d, 64, -1)); /* the header is not code */
        ability(d, before, sizeof(before), 1); u16(d - 2, 48);
        CHECK(asksFor(d, 64, 5)); /* E0's header at -4 does not count */
        ability(d, spawns, sizeof(spawns), 1); d[42] = 4;
        CHECK(asksFor(d, 64, 7)); /* E0's header at 40, from its operand */
        ability(d, jump, sizeof(jump), 1);
        CHECK(asksFor(d, 64, 7));
        ability(d, branch, sizeof(branch), 1);
        CHECK(asksFor(d, 64, 7));
        ability(d, self, sizeof(self), 0);
        CHECK(asksFor(d, 64, -1)); /* a jump to itself ends */
        CHECK(asksFor(NULL, 64, -1));
        ability(d, ask, sizeof(ask), 0);
        CHECK(asksFor(d, 7, -1)); /* no whole header */
    }
    printf("Battle FX bounds: %d checks passed\n", checks);
    return 0;
}
