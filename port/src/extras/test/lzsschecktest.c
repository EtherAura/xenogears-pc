/* The LZSS stream check (files.c): xgLzssCheck's walk and its refusals on synthetic streams, and
 * xgLzssCheckIn's room. And a field archive's section (field_assets.c): xgFieldSectionBytes ends it
 * at the next one, where the check takes the dialogue's stream, and refuses offsets, sections and
 * sizes out of range. */
#include "extras/field_assets.h"
#include "extras/files.h"
#include "extras/sandbox.h"
#include "common.h"
#include "main/memory.h"
#include "pc_convert.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* files.c's decoders run game code in a sandbox; the check must not reach them. */
void decompress(void* src, void* dst) { (void)src; (void)dst; abort(); }
void** pcRelocTable(u32* data) { (void)data; abort(); }
XgSandbox* xgSandboxCreate(const char* const* modules, size_t heapBytes) { (void)modules; (void)heapBytes; abort(); }
void xgSandboxReset(XgSandbox* sb, int clearVram) { (void)sb; (void)clearVram; abort(); }
void xgSandboxEnter(XgSandbox* sb) { (void)sb; abort(); }
void xgSandboxLeave(XgSandbox* sb) { (void)sb; abort(); }
void* xgSandboxCopy(const void* data, size_t size) { (void)data; (void)size; abort(); }
void* xgSandboxAlloc(size_t size) { (void)size; abort(); }

#define PAD 16 /* files.h: every buffer carries 16 zero bytes after its size */
#define MAX_TOTAL (32u << 20)

static int checks;
static void check(int yes, const char* name) { ++checks; if (!yes) { fprintf(stderr, "FAIL: %s\n", name); exit(1); } }
static void put32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

/* A group of flags 0x00 and 8 literals, then groups of flags 0xFF with 8 references
 * (01 F0: back 1, 15 + 3 = 18 bytes each) until the output reaches total. Returns the
 * walk's end (bytes used); d must hold it plus PAD, zeroed. */
static int buildFill(uint8_t* d, uint32_t total) {
    put32(d, total);
    int i = 4;
    uint32_t o = 0;
    d[i++] = 0x00;
    for (int k = 0; k < 8; k++) {
        d[i++] = (uint8_t)('A' + k);
        o++;
    }
    while (o < total) {
        d[i++] = 0xFF;
        for (int k = 0; k < 8; k++) {
            d[i++] = 0x01;
            d[i++] = 0xF0;
            o += 18;
        }
    }
    return i;
}

int main(void) {
    int used;

    /* (a) total 8, flags 0x00 and 8 literals: 13 bytes. */
    uint8_t a[13 + PAD] = {0};
    put32(a, 8);
    a[4] = 0x00;
    memcpy(a + 5, "ABCDEFGH", 8);
    used = -1;
    check(xgLzssCheck(a, 13, &used) == 8 && used == 13, "(a) literals only");

    /* (b) total 12: flags 0x10, 4 literals, a reference (04 10: back 4, 1 + 3 = 4 bytes),
     * 3 literals (o = 11); then flags 0x00 and 8 literals (o = 19). 23 bytes. */
    uint8_t b[23 + PAD] = {0};
    put32(b, 12);
    b[4] = 0x10;
    memcpy(b + 5, "ABCD", 4);
    b[9] = 0x04;
    b[10] = 0x10;
    memcpy(b + 11, "EFG", 3);
    b[14] = 0x00;
    memcpy(b + 15, "HIJKLMNO", 8);
    used = -1;
    check(xgLzssCheck(b, 23, &used) == 12 && used == 23, "(b) a reference, two groups");

    /* (c) A reference with back 0. total 8; flags 0x02: a literal, the reference 00 00, then 6
     * literals (14 bytes). Only back == 0 refuses it: back 0 is not past o = 1, the size and
     * ratio pass (8 * 9 + 64 >= 10 * 8), and the walk would end at i = 14 with o = 10. */
    uint8_t c[14 + PAD] = {0};
    put32(c, 8);
    c[4] = 0x02;
    c[5] = 'A';
    c[6] = 0x00;
    c[7] = 0x00;
    memcpy(c + 8, "BCDEFG", 6);
    check(xgLzssCheck(c, 14, &used) == -1, "(c) back 0 refused");

    /* (d) A first-group reference with back 1 while the output is 0. total 8; flags 0x01: the
     * reference 01 00 (back 1, 3 bytes), then 7 literals (14 bytes). Only back > o refuses it:
     * back is not 0, the size and ratio pass, and the walk would end at i = 14 with o = 10. */
    uint8_t dd[14 + PAD] = {0};
    put32(dd, 8);
    dd[4] = 0x01;
    dd[5] = 0x01;
    dd[6] = 0x00;
    memcpy(dd + 7, "ABCDEFG", 7);
    check(xgLzssCheck(dd, 14, &used) == -1, "(d) reference before any output refused");

    /* (e) size < 6: (a)'s stream with size 5. Only the size refuses it: the ratio passes
     * (8 * 9 + 64 >= 1 * 8), the walk stays inside size + 16 (it ends at i = 13 < 21), and
     * 13 is not below 5 - 64. */
    check(xgLzssCheck(a, 5, &used) == -1, "(e) size 5 refused");

    /* (f) total 4 with size 200: 4 * 9 + 64 = 100 < 196 * 8 = 1568, the ratio refuses it.
     * The fill rule would refuse this one too: no stream of total 4 walks past one group
     * (at most 4 + 17 bytes), short of 200 - 64. */
    uint8_t f[200 + PAD] = {0};
    put32(f, 4);
    check(xgLzssCheck(f, 200, &used) == -1, "(f) total 4, size 200 refused");
    /* (f') The ratio alone: total 4; flags 0xFE: a literal, then 7 references 01 00 (back 1,
     * 3 bytes) - 20 bytes. 100 < 16 * 8 = 128 refuses it; the walk is sound (back 1 <= o from
     * the first literal on) and ends at i = 20, inside the size and not below 20 - 64. */
    uint8_t f2[20 + PAD] = {0};
    put32(f2, 4);
    f2[4] = 0xFE;
    f2[5] = 'A';
    for (int k = 0; k < 7; k++) {
        f2[6 + 2 * k] = 0x01;
        f2[7 + 2 * k] = 0x00;
    }
    check(xgLzssCheck(f2, 20, &used) == -1, "(f') ratio alone refused");

    /* (g) The stream fills the data: total 296; flags 0x00 and 8 literals (o = 8, i = 13); two
     * groups of flags 0xFF and 8 references of 18 bytes (o = 152, i = 30; o = 296, i = 47). */
    uint8_t g[120 + PAD] = {0};
    check(buildFill(g, 296) == 47, "(g) stream is 47 bytes");
    used = -1;
    check(xgLzssCheck(g, 111, &used) == 296 && used == 47, "(g) 47 >= 111 - 64 passes");
    /* With size 120 only the fill rule refuses it: the ratio still passes
     * (296 * 9 + 64 = 2728 >= 116 * 8 = 928), and 47 < 120 - 64. */
    check(xgLzssCheck(g, 120, &used) == -1, "(g) 47 < 120 - 64 refused");

    /* (h) total past 32 MiB. The same kind of stream, built for 32 MiB + 1: its walk ends at
     * the same group for total 32 MiB (8 + 144 * 233016 < 32 MiB <= 32 MiB + 1 <=
     * 8 + 144 * 233017), so with total 32 MiB it passes, which shows that only the 32 MiB
     * limit refuses total 32 MiB + 1 (size, ratio, walk and fill all pass). */
    size_t bigCap = 4 + 9 + 17 * 233017 + PAD;
    uint8_t* h = calloc(1, bigCap);
    check(h != NULL, "(h) allocation");
    int hUsed = buildFill(h, MAX_TOTAL + 1);
    check(hUsed == 13 + 17 * 233017, "(h) stream length");
    put32(h, MAX_TOTAL);
    used = -1;
    check(xgLzssCheck(h, hUsed, &used) == (int)MAX_TOTAL && used == hUsed, "(h) total 32 MiB passes");
    put32(h, MAX_TOTAL + 1);
    check(xgLzssCheck(h, hUsed, &used) == -1, "(h) total 32 MiB + 1 refused");
    free(h);

    /* (i) The bytes after the size (room). total 8; flags 0x80: 7 literals (i = 12), then the
     * reference 01 00 (back 1, 3 bytes): the walk ends at i = 14 with o = 10. With size 12 the
     * reference lies past the size: its byte 01 counts only when room holds it, and as 0 it is
     * back 0, refused. */
    uint8_t s[12 + PAD] = {0};
    put32(s, 8);
    s[4] = 0x80;
    memcpy(s + 5, "ABCDEFG", 7);
    s[12] = 0x01;
    check(xgLzssCheckIn(s, 12, 0, &used) == -1, "(i) reference past the size, room 0 refused");
    check(xgLzssCheckIn(s, 12, -1, &used) == -1, "(i) room -1 is room 0");
    check(xgLzssCheckIn(s, 12, 1, &used) == 8, "(i) room 1 holds the 01, the 00 counts as 0");
    check(xgLzssCheckIn(s, 12, 2, &used) == 8, "(i) room 2 holds the reference");
    used = -1;
    check(xgLzssCheck(s, 12, &used) == 8 && used == 14, "(i) xgLzssCheck is room 16");

    /* (j) The same stream whole, size 14: the FF bytes after it are not part of it. */
    uint8_t s2[14 + PAD];
    memset(s2, 0xFF, sizeof(s2));
    memcpy(s2, s, 14);
    used = -1;
    check(xgLzssCheckIn(s2, 14, 0, &used) == 8 && used == 14, "(j) stream ends at the size, room 0");

    /* (k) A literal past the size is stepped over whatever it is: total 8, flags 0x00 and 8
     * literals, the last at i = 12 = size. */
    uint8_t l[12 + PAD];
    memset(l, 0x55, sizeof(l));
    put32(l, 8);
    l[4] = 0x00;
    memcpy(l + 5, "ABCDEFG", 7);
    used = -1;
    check(xgLzssCheckIn(l, 12, 0, &used) == 8 && used == 13, "(k) literal past the size, room 0");

    /* (l) A flags byte past the size: total 12, flags 0x00 and 8 literals (o = 8, i = 13 = size),
     * then FF bytes. With room 0 the next flags count as 0, 8 literals (o = 16, i = 22); with
     * room 16 they are FF, and the reference FF FF goes back 4095, past o = 8. */
    uint8_t m[13 + PAD];
    memset(m, 0xFF, sizeof(m));
    put32(m, 12);
    m[4] = 0x00;
    memcpy(m + 5, "ABCDEFGH", 8);
    used = -1;
    check(xgLzssCheckIn(m, 13, 0, &used) == 12 && used == 22, "(l) flags past the size, room 0");
    check(xgLzssCheckIn(m, 13, 16, &used) == -1, "(l) flags past the size, room 16 refused");

    /* (m) A field archive of 488 bytes: the nine offsets at 0x130, sections 0 to 6 absent, the
     * dialogue (7) at 340, (g)'s stream of 47 bytes in 48, and the triggers (8) at 388, 100 bytes.
     * To the archive's end the dialogue is 148 bytes, and 47 < 148 - 64 refuses it. */
    enum { SIZE = 488, OFFSETS = 0x130, TEXT = 340, TRIGGERS = 388 };
    uint8_t field[SIZE + PAD] = {0};
    uint8_t* text = field + OFFSETS + 4 * 7;
    uint8_t* triggers = field + OFFSETS + 4 * 8;
    put32(text, TEXT);
    put32(triggers, TRIGGERS);
    check(buildFill(field + TEXT, 296) == 47, "(m) dialogue is 47 bytes");
    check(xgLzssCheck(field + TEXT, SIZE - TEXT, &used) == -1, "(m) dialogue to the archive's end refused");
    int at = -1;
    int bytes = xgFieldSectionBytes(field, SIZE, 7, &at);
    check(at == TEXT && bytes == 48, "(m) dialogue ends at the triggers");
    check(xgLzssCheck(field + at, bytes, &used) == 296, "(m) dialogue to the triggers passes");
    at = -1;
    check(xgFieldSectionBytes(field, SIZE, 8, &at) == 100 && at == TRIGGERS, "(m) triggers end the archive");

    /* (n) No next section: the triggers' offset 0, then the archive's size. */
    put32(triggers, 0);
    check(xgFieldSectionBytes(field, SIZE, 7, &at) == 148, "(n) triggers at 0 end nothing");
    put32(triggers, SIZE);
    check(xgFieldSectionBytes(field, SIZE, 7, &at) == 148, "(n) triggers at the size end nothing");
    put32(triggers, TRIGGERS);

    /* (o) The section's own offset: 0, the archive's size, and one that is negative as an int. */
    put32(text, 0);
    check(xgFieldSectionBytes(field, SIZE, 7, &at) == 0, "(o) offset 0 is no section");
    put32(text, SIZE);
    check(xgFieldSectionBytes(field, SIZE, 7, &at) == 0, "(o) offset at the size refused");
    put32(text, 0xFFFFFFFFu);
    check(xgFieldSectionBytes(field, SIZE, 7, &at) == 0, "(o) offset 0xFFFFFFFF refused");
    put32(text, TEXT);

    /* (p) No such section. The words beside the offsets would pass as one: section 8's size
     * before them (100 here), the dialogue's first word after them (296). */
    put32(field + OFFSETS - 4, 100);
    check(xgFieldSectionBytes(field, SIZE, -1, &at) == 0, "(p) section -1 refused");
    check(xgFieldSectionBytes(field, SIZE, 9, &at) == 0, "(p) section 9 refused");

    /* (q) Too short for the nine offsets: 0x153 bytes, and none at all. With the dialogue at 4
     * only the size refuses 0x153: at 0x154 it is a section. */
    check(xgFieldSectionBytes(field, 0x153, 7, &at) == 0, "(q) size 0x153 refused");
    put32(text, 4);
    check(xgFieldSectionBytes(field, 0x153, 7, &at) == 0, "(q) size 0x153 alone refused");
    check(xgFieldSectionBytes(field, 0x154, 7, &at) == 0x150 && at == 4, "(q) size 0x154 holds the offsets");
    put32(text, TEXT);
    check(xgFieldSectionBytes(NULL, 0, 7, &at) == 0, "(q) no archive");

    printf("lzss check: %d checks passed\n", checks);
    return 0;
}
