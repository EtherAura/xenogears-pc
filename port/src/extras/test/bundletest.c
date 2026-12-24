/* files.c on synthetic bytes: the offset bundle reader (xgBundleParse, xgBundleMember), the TIM block reader (xgTimBlocks),
 * the TIM reader (xgTimParse), the sprite sheet check (xgSheetCheck), the Gear animation file check (xgMechaAnimCheck),
 * the model archive's part count (xgModelParts), the packed-upload check (xgTexturesCheck), the Gear model bundle check
 * (xgMechaModelCheck), the model archive's mesh blocks and dynamic-vertex tables (xgModelConvertible), the lists those
 * tables name (xgModelMorphsInside), the Gear's bone count (xgMechaBoneCount), where a part's vertices and display
 * list lie (xgModelPartInside), the Battling fighter's bones and model archive (xgBattlingSkeletonCheck), its texture
 * block (xgBattlingTextureCheck), its animations' records (xgBattlingAnimCheck) and their keys (xgBattlingKeysCheck),
 * the vertices and normals a model part's primitives name (xgModelIndicesInside), the Gear animation file's program to
 * start (xgMechaAnimStarts), the programs it holds by their ids (xgMechaProgramThere), the world map archive's text bank
 * and exit lists (xgWorldExitLists). */
#include "extras/files.h"
#include "extras/sandbox.h"
#include "common.h"
#include "main/memory.h"
#include "pc_convert.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* files.c's decoders run game code in a sandbox; the bundle reader must not reach them. */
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
static void put32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

int main(void) {
    XgBundle b;
    int size;

    /* (a) An end offset announced, but the data stops before it: the bytes after the data are not read. */
    static const uint8_t a[12] = {0x01, 0, 0, 0, 0x0C, 0, 0, 0, 0x0C, 0, 0, 0};
    check(xgBundleParse(a, 8, &b) == 0, "(a) end offset past the data refused");

    /* (b) Two members, no end offset. */
    uint8_t d[20] = {0};
    put32(d, 2); put32(d + 4, 12); put32(d + 8, 14);
    memset(&b, 0, sizeof(b));
    check(xgBundleParse(d, 16, &b) == 1 && b.count == 2 && b.hasEnd == 0 && b.end == 16, "(b) two members, no end");
    size = -1;
    check(xgBundleMember(d, 16, &b, 0, &size) == 12 && size == 2, "(b) member 0");
    size = -1;
    check(xgBundleMember(d, 16, &b, 1, &size) == 14 && size == 2, "(b) member 1");
    check(xgBundleMember(d, 16, &b, 2, &size) == -1, "(b) member 2 out of range");
    check(xgBundleMember(d, 16, &b, -1, &size) == -1, "(b) member -1 out of range");

    /* (c) Two members and an end offset inside the data. */
    memset(d, 0, sizeof(d));
    put32(d, 2); put32(d + 4, 16); put32(d + 8, 18); put32(d + 12, 20);
    memset(&b, 0, sizeof(b));
    check(xgBundleParse(d, 20, &b) == 1 && b.count == 2 && b.hasEnd == 1 && b.end == 20, "(c) end offset");

    /* (d) A descending offset, no members, too many members. */
    memset(d, 0, sizeof(d));
    put32(d, 2); put32(d + 4, 12); put32(d + 8, 10);
    check(xgBundleParse(d, 16, &b) == 0, "(d) descending offset refused");
    memset(d, 0, sizeof(d));
    put32(d, 0); put32(d + 4, 4);
    check(xgBundleParse(d, 16, &b) == 0, "(d) count 0 refused");
    size_t bigSize = 8 + 4 * 4098;
    uint8_t* big = calloc(1, bigSize);
    check(big != NULL, "(d) allocation");
    put32(big, 4097); put32(big + 4, 4 * 4097 + 4);
    check(xgBundleParse(big, (int)bigSize, &b) == 0, "(d) count 4097 refused");
    free(big);

    /* (e) An end offset up to 2048 past the data is clamped to it; one beyond that or below the last member is refused. */
    uint8_t e[20] = {0};
    put32(e, 2); put32(e + 4, 16); put32(e + 8, 18); put32(e + 12, 2068);
    memset(&b, 0, sizeof(b));
    check(xgBundleParse(e, 20, &b) == 1 && b.hasEnd == 1 && b.end == 20, "(e) end offset 2048 past the data clamped");
    size = -1;
    check(xgBundleMember(e, 20, &b, 1, &size) == 18 && size == 2, "(e) last member stops at the data's end");
    put32(e + 12, 2069);
    check(xgBundleParse(e, 20, &b) == 0, "(e) end offset 2049 past the data refused");
    put32(e + 12, 17);
    check(xgBundleParse(e, 20, &b) == 0, "(e) end offset below the last member refused");
    put32(e + 12, 19);
    memset(&b, 0, sizeof(b));
    size = -1;
    check(xgBundleParse(e, 20, &b) == 1 && b.end == 19 && xgBundleMember(e, 20, &b, 1, &size) == 18 && size == 1,
          "(e) last member stops at the end offset");

    /* (f) No end offset: a member offset past the data, then an empty member before the last one. */
    memset(d, 0, sizeof(d));
    put32(d, 2); put32(d + 4, 12); put32(d + 8, 17);
    check(xgBundleParse(d, 16, &b) == 0, "(f) member offset past the data refused");
    put32(d + 8, 12);
    memset(&b, 0, sizeof(b));
    check(xgBundleParse(d, 16, &b) == 1, "(f) equal offsets");
    size = -1;
    check(xgBundleMember(d, 16, &b, 0, &size) == 12 && size == 0, "(f) empty member");
    size = -1;
    check(xgBundleMember(d, 16, &b, 1, &size) == 12 && size == 4, "(f) last member runs to the data's end");

    /* (g) A TIM of 44 bytes: a 2 x 2 CLUT block at 8 and a 2 x 1 picture block at 28. Then its offset, lengths,
     * sizes and id made hostile, one at a time. */
    uint8_t t[64] = {0};
    XgTimBlock blocks[2];
    int next = -1;
    put32(t, 0x10); put32(t + 4, 8);
    put32(t + 8, 20); put32(t + 12, 16 | 480 << 16); put32(t + 16, 2 | 2 << 16);
    put32(t + 28, 16); put32(t + 32, 64); put32(t + 36, 2 | 1 << 16);
    memset(blocks, 0, sizeof(blocks));
    check(xgTimBlocks(t, 44, 0, blocks, &next) == 2 && next == 44, "(g) two blocks, then the TIM's end");
    check(blocks[0].x == 16 && blocks[0].y == 480 && blocks[0].w == 2 && blocks[0].h == 2 && blocks[0].pixels == 20,
          "(g) the CLUT block");
    check(blocks[1].x == 64 && blocks[1].y == 0 && blocks[1].w == 2 && blocks[1].h == 1 && blocks[1].pixels == 40,
          "(g) the picture block");
    next = -1;
    check(xgTimBlocks(t, 43, 0, blocks, &next) == 1 && next == 0, "(g) picture a byte past the data left out");
    next = -1;
    check(xgTimBlocks(t, 44, 0x7FFFFFF8, blocks, &next) == 0 && next == 0, "(g) offset near 2^31 refused");
    check(xgTimBlocks(t, 44, 37, blocks, &next) == 0, "(g) offset without room for a header refused");
    put32(t + 8, 0x80000000u);
    next = -1;
    check(xgTimBlocks(t, 44, 0, blocks, &next) == 1 && next == 0, "(g) CLUT length 2^31 stops after the CLUT");
    put32(t + 8, 11);
    next = -1;
    check(xgTimBlocks(t, 44, 0, blocks, &next) == 1 && next == 0, "(g) CLUT length below its header stops after the CLUT");
    put32(t + 8, 20);
    put32(t + 36, 0x80008000u);
    next = -1;
    check(xgTimBlocks(t, 44, 0, blocks, &next) == 1 && next == 44, "(g) picture of 2^31 bytes left out");
    put32(t + 36, 2 | 1 << 16);
    put32(t + 4, 0); put32(t + 8, 0xFFFFFFF8u);
    next = -1;
    check(xgTimBlocks(t, 44, 0, blocks, &next) == 1 && next == 0, "(g) picture length 2^32 - 8 does not go back");
    put32(t, 0x11);
    check(xgTimBlocks(t, 44, 0, blocks, &next) == 0, "(g) another id refused");

    /* (h) The TIM reader. 33025 x 65026 words are 2^32 + 4 bytes: a block of 16 bytes does not hold them, as a picture
     * or as a CLUT. Then a valid 4-bit TIM of 66 bytes, whole and cut short at every length. */
    XgTim tim;
    uint8_t a24[24] = {0};
    put32(a24, 0x10); put32(a24 + 4, 2); put32(a24 + 8, 16); put32(a24 + 16, 33025 | 65026u << 16);
    check(xgTimParse(a24, 24, &tim) == 0, "(h) picture of 2^32 + 4 bytes refused");
    put32(a24 + 16, 2 | 1 << 16);
    check(xgTimParse(a24, 24, &tim) == 1 && tim.size == 24 && tim.imgW == 2, "(h) picture of 4 bytes");
    uint8_t c[38] = {0};
    put32(c, 0x10); put32(c + 4, 8); put32(c + 8, 16); put32(c + 16, 33025 | 65026u << 16);
    put32(c + 24, 14); put32(c + 32, 1 | 1 << 16);
    check(xgTimParse(c, 38, &tim) == 0, "(h) CLUT of 2^32 + 4 bytes refused");
    uint8_t v[66] = {0};
    put32(v, 0x10); put32(v + 4, 8); put32(v + 8, 44); put32(v + 16, 16 | 1 << 16);
    put32(v + 52, 14); put32(v + 60, 1 | 1 << 16);
    check(xgTimParse(v, 66, &tim) == 1 && tim.bpp == 4 && tim.width == 4 && tim.size == 66, "(h) 4-bit TIM");
    int accepted = 0;
    for (int n = 0; n < 66; n++) {
        accepted += xgTimParse(v, n, &tim) != 0;
    }
    check(accepted == 0, "(h) 4-bit TIM cut short refused at every length");

    /* (i) A sprite sheet at 8 with one 2 x 3 page at 16, ending at 32. Then the data cut short, and the sheet's place,
     * page offset, page size and count made hostile, one at a time. Last, 16 and 17 empty pages. */
    uint8_t s[64] = {0};
    put32(s + 8, 1); put32(s + 12, 8); put32(s + 16, 2 | 3 << 16);
    check(xgSheetCheck(s, 32, 8) == 1, "(i) one page up to the data's end");
    check(xgSheetCheck(s, 31, 8) == 0, "(i) page a byte past the data refused");
    check(xgSheetCheck(s, 15, 8) == 0, "(i) page table cut short refused");
    check(xgSheetCheck(s, 64, 61) == 0, "(i) offset without room for a count refused");
    check(xgSheetCheck(s, 64, -1) == 0, "(i) offset -1 refused");
    put32(s + 12, 0x7FFFFFF0);
    check(xgSheetCheck(s, 64, 8) == 0, "(i) page offset near 2^31 refused");
    put32(s + 12, 0xFFFFFFF4u);
    check(xgSheetCheck(s, 64, 8) == 0, "(i) page before the data refused");
    put32(s + 12, 0xFFFFFFF8u);
    check(xgSheetCheck(s, 64, 8) == 1, "(i) empty page at the data's start");
    put32(s + 12, 8);
    put32(s + 16, 0xFFFFFFFFu);
    check(xgSheetCheck(s, 64, 8) == 0, "(i) page of 65535 x 65535 refused");
    put32(s + 16, 2 | 3 << 16);
    put32(s + 8, 0);
    check(xgSheetCheck(s, 64, 8) == 0, "(i) no pages refused");
    uint8_t m[128] = {0};
    for (int i = 0; i <= 16; i++) {
        put32(m + 12 + 4 * i, 72);
    }
    put32(m + 8, 16);
    check(xgSheetCheck(m, 128, 8) == 16, "(i) 16 pages");
    put32(m + 8, 17);
    check(xgSheetCheck(m, 128, 8) == 0, "(i) 17 pages refused");

    /* (j) A Gear animation file of 40 bytes: its table at 0, the animations' at 12, the keyframes' at 24 and the sound's
     * at 32, up to the end. Then the data cut short, and one word at a time changed. */
    uint8_t f[64] = {0};
    put32(f, 2); put32(f + 4, 12); put32(f + 8, 32);
    put32(f + 12, 2); put32(f + 16, 12); put32(f + 20, 28);
    put32(f + 24, 1); put32(f + 28, 20);
    put32(f + 32, 1); put32(f + 36, 12);
    check(xgMechaAnimCheck(f, 40) == 1, "(j) four tables up to the data's end");
    check(xgMechaAnimCheck(f, 39) == 0, "(j) sound table a byte past the data refused");
    check(xgMechaAnimCheck(f, 8) == 0, "(j) file's table cut short refused");
    put32(f + 8, 40);
    check(xgMechaAnimCheck(f, 40) == 1, "(j) empty sound table at the data's end");
    put32(f + 8, 41);
    check(xgMechaAnimCheck(f, 40) == 0, "(j) sound table past the data's end refused");
    put32(f + 8, 32);
    put32(f + 4, 0x7FFFFFF0);
    check(xgMechaAnimCheck(f, 40) == 0, "(j) animation table near 2^31 refused");
    put32(f + 4, 12);
    put32(f + 16, 0xFFFFFFF4u);
    check(xgMechaAnimCheck(f, 40) == 0, "(j) keyframe table's offset does not wrap to 0");
    put32(f + 16, 12);
    put32(f + 24, 3);
    check(xgMechaAnimCheck(f, 40) == 1, "(j) three keyframes up to the data's end");
    put32(f + 24, 4);
    check(xgMechaAnimCheck(f, 40) == 0, "(j) four keyframes refused");
    put32(f + 24, 0x40000000);
    check(xgMechaAnimCheck(f, 40) == 0, "(j) 2^30 keyframes refused");
    put32(f + 24, 1);
    put32(f, 1);
    check(xgMechaAnimCheck(f, 40) == 0, "(j) one table refused");
    put32(f, 2);
    put32(f + 12, 0);
    check(xgMechaAnimCheck(f, 40) == 0, "(j) no keyframe table refused");
    put32(f + 12, 2);

    /* (k) A model archive's header and part table: one part ends at 72, two at 128. Then the data cut short, the count
     * made hostile, and one header word at a time changed. */
    uint8_t p[128] = {0};
    put32(p, 1);
    check(xgModelParts(p, 72) == 1, "(k) one part up to the data's end");
    check(xgModelParts(p, 71) == 0, "(k) part a byte past the data refused");
    check(xgModelParts(p, 15) == 0, "(k) header cut short refused");
    put32(p, 2);
    check(xgModelParts(p, 128) == 2, "(k) two parts up to the data's end");
    check(xgModelParts(p, 127) == 0, "(k) second part a byte past the data refused");
    put32(p, 4096);
    check(xgModelParts(p, 16) == 0, "(k) 4096 parts in a bare header refused");
    put32(p, 0);
    check(xgModelParts(p, 72) == 0, "(k) no parts refused");
    put32(p, 1);
    put32(p + 4, 2);
    check(xgModelParts(p, 72) == 1, "(k) flag bit 1 alone");
    put32(p + 4, 1);
    check(xgModelParts(p, 72) == 0, "(k) relocated flag refused");
    put32(p + 4, 3);
    check(xgModelParts(p, 72) == 0, "(k) relocated flag with bit 1 refused");
    put32(p + 4, 0);
    put32(p + 8, 1);
    check(xgModelParts(p, 72) == 0, "(k) word 8 not 0 refused");
    put32(p + 8, 0);
    put32(p + 12, 1);
    check(xgModelParts(p, 72) == 0, "(k) word 12 not 0 refused");
    put32(p + 12, 0);

    /* (l) Packed uploads: one 2 x 2 record at 8, ending at 32. Then the data cut short, and the record's tag and size and
     * the count changed, one at a time. Last, two records at 12 and 36, ending at 60. */
    uint8_t one[32] = {0};
    put32(one, 1); put32(one + 4, 8); put32(one + 8, 0x1100); put32(one + 20, 2 | 2 << 16);
    check(xgTexturesCheck(one, 32) == 1, "(l) one record up to the data's end");
    check(xgTexturesCheck(one, 31) == 0, "(l) record a byte past the data refused");
    put32(one + 8, 0x1101);
    check(xgTexturesCheck(one, 32) == 1, "(l) CLUT record");
    put32(one + 8, 0x1102);
    check(xgTexturesCheck(one, 32) == 0, "(l) another tag refused");
    put32(one + 8, 0x1100);
    put32(one + 20, 2);
    check(xgTexturesCheck(one, 32) == 0, "(l) record of height 0 refused");
    put32(one + 20, 2 | 2 << 16);
    put32(one, 0);
    check(xgTexturesCheck(one, 32) == 0, "(l) no records refused");
    put32(one, 0x40000000);
    check(xgTexturesCheck(one, 32) == 0, "(l) 2^30 records refused");
    uint8_t two[60] = {0};
    put32(two, 2); put32(two + 4, 12); put32(two + 8, 36);
    put32(two + 12, 0x1100); put32(two + 24, 2 | 2 << 16);
    put32(two + 36, 0x1101); put32(two + 48, 2 | 2 << 16);
    check(xgTexturesCheck(two, 60) == 2, "(l) two records up to the data's end");
    check(xgTexturesCheck(two, 51) == 0, "(l) second record's header cut short refused");

    /* (m) A Gear model bundle of 68 bytes: its table at 0, the gear table at 20 with the parameters at 28, an archive of no
     * parts at 48, the bones at 64 and the textures at the end. Then the data cut short, and one word at a time changed. */
    uint8_t g[128] = {0};
    put32(g, 4); put32(g + 4, 68); put32(g + 8, 48); put32(g + 12, 64); put32(g + 16, 20);
    put32(g + 20, 1); put32(g + 24, 8);
    check(xgMechaModelCheck(g, 68) == 1, "(m) textures at the data's end");
    check(xgMechaModelCheck(g, 63) == 0, "(m) bones past the data's end refused");
    check(xgMechaModelCheck(g, 19) == 0, "(m) bundle's table cut short refused");
    put32(g, 3);
    check(xgMechaModelCheck(g, 68) == 0, "(m) three offsets refused");
    put32(g, 4);
    put32(g + 4, 69);
    check(xgMechaModelCheck(g, 68) == 0, "(m) textures past the data's end refused");
    put32(g + 4, 68);
    put32(g + 8, 49);
    check(xgMechaModelCheck(g, 68) == 0, "(m) archive without room for its header refused");
    put32(g + 8, 48);
    put32(g + 12, 68);
    check(xgMechaModelCheck(g, 68) == 1, "(m) bones at the data's end");
    put32(g + 12, 69);
    check(xgMechaModelCheck(g, 68) == 0, "(m) bones a byte past the data's end refused");
    put32(g + 12, 64);
    put32(g + 16, 0x7FFFFFF0);
    check(xgMechaModelCheck(g, 68) == 0, "(m) gear table near 2^31 refused");
    put32(g + 16, 20);
    put32(g + 20, 0);
    check(xgMechaModelCheck(g, 68) == 0, "(m) no parameters refused");
    put32(g + 20, 1);
    put32(g + 24, 44);
    check(xgMechaModelCheck(g, 68) == 1, "(m) parameters 4 bytes before the data's end");
    put32(g + 24, 45);
    check(xgMechaModelCheck(g, 68) == 0, "(m) parameters 3 bytes before the data's end refused");
    put32(g + 24, 0xFFFFFFF0u);
    check(xgMechaModelCheck(g, 68) == 0, "(m) parameters' offset does not wrap to 4");
    put32(g + 24, 8);
    put32(g + 48, 1);
    check(xgMechaModelCheck(g, 68) == 0, "(m) archive's part past the bones refused");
    put32(g + 48, 0);

    /* (n) A model archive of one part: one mesh block of one primitive at 72, a dynamic-vertex table of two entries at 84,
     * ending at 112. Then the data cut short, with the table and without, and one word at a time changed. */
    uint8_t q[128] = {0};
    put32(q, 1); put32(q + 20, 1 << 16); put32(q + 32, 72); put32(q + 44, 84);
    put32(q + 72, 1 << 16); put32(q + 84, 1);
    check(xgModelConvertible(q, 112) == 1, "(n) dynamic table up to the data's end");
    check(xgModelConvertible(q, 111) == 0, "(n) dynamic table a byte past the data refused");
    put32(q + 44, 0);
    check(xgModelConvertible(q, 84) == 1, "(n) no dynamic table, mesh block up to the data's end");
    check(xgModelConvertible(q, 83) == 0, "(n) mesh block a byte past the data refused");
    put32(q + 44, 84);
    put32(q + 32, 0x7FFFFFF0);
    check(xgModelConvertible(q, 112) == 0, "(n) mesh blocks near 2^31 refused");
    put32(q + 32, 72);
    put32(q + 72, 16 | 1 << 16);
    check(xgModelConvertible(q, 112) == 1, "(n) primitive type 16");
    put32(q + 72, 17 | 1 << 16);
    check(xgModelConvertible(q, 112) == 0, "(n) primitive type 17 refused");
    put32(q + 72, 0xFFFF0000u);
    check(xgModelConvertible(q, 112) == 0, "(n) primitive count -1 refused");
    put32(q + 72, 1 << 16);
    put32(q + 44, 0xFFFFFFF0u);
    check(xgModelConvertible(q, 112) == 0, "(n) dynamic table's offset does not wrap");
    put32(q + 44, 84);
    put32(q + 84, 0);
    check(xgModelConvertible(q, 112) == 1, "(n) dynamic table of the last entry alone");
    put32(q + 84, 0x7FFFFFFF);
    check(xgModelConvertible(q, 112) == 0, "(n) dynamic table of 2^31 entries refused");
    put32(q + 84, 0xFFFFFFFFu);
    check(xgModelConvertible(q, 112) == 0, "(n) dynamic table's count -1 refused");
    put32(q + 84, 1);
    put32(q + 20, 0);
    put32(q + 32, 0x7FFFFFF0);
    check(xgModelConvertible(q, 112) == 1, "(n) no mesh blocks, whatever their offset");

    /* (o) A Gear model bundle of 168 bytes whose archive, from 48 up to the bones at 160, has one part: one mesh block of
     * one primitive at 120, no dynamic-vertex table. Then the block and the table moved up to the bones and a byte past
     * them, and one word at a time changed. */
    uint8_t h[256] = {0};
    put32(h, 4); put32(h + 4, 168); put32(h + 8, 48); put32(h + 12, 160); put32(h + 16, 20);
    put32(h + 20, 1); put32(h + 24, 8);
    put32(h + 48, 1); put32(h + 64, 3 << 16); put32(h + 68, 1 | 1 << 16);
    put32(h + 72, 84); put32(h + 76, 84); put32(h + 80, 72); put32(h + 84, 108);
    put32(h + 120, 1 << 16);
    put32(h + 160, 0xFFFF0000u); put32(h + 164, 1);
    check(xgMechaModelCheck(h, 168) == 1, "(o) archive of one part");
    put32(h + 80, 0x7FFFFFF0);
    check(xgMechaModelCheck(h, 168) == 0, "(o) mesh blocks near 2^31 refused");
    put32(h + 80, 72);
    put32(h + 120, 16 | 1 << 16);
    check(xgMechaModelCheck(h, 168) == 1, "(o) primitive type 16");
    put32(h + 120, 17 | 1 << 16);
    check(xgMechaModelCheck(h, 168) == 0, "(o) primitive type 17 refused");
    put32(h + 120, 0xFFFF0000u);
    check(xgMechaModelCheck(h, 168) == 0, "(o) primitive count -1 refused");
    put32(h + 120, 1 << 16);
    put32(h + 80, 100);
    put32(h + 148, 1 << 16);
    check(xgMechaModelCheck(h, 168) == 1, "(o) mesh block up to the bones");
    put32(h + 148, 0);
    put32(h + 80, 101);
    put32(h + 149, 1 << 16);
    check(xgMechaModelCheck(h, 168) == 0, "(o) mesh block a byte past the bones refused");
    put32(h + 149, 0);
    put32(h + 80, 72);
    put32(h + 92, 96);
    check(xgMechaModelCheck(h, 168) == 1, "(o) dynamic table up to the bones");
    put32(h + 92, 97);
    check(xgMechaModelCheck(h, 168) == 0, "(o) dynamic table a byte past the bones refused");
    put32(h + 92, 0);

    /* (p) A part of three vertices with normals, its dynamic-vertex table at 72: one entry, its position at 100 and its
     * normal at 108, both of vertex 2, then the last entry's indices 0 and 2 at 116, ending at 120. Then the data cut
     * short, and one word at a time changed. */
    uint8_t w[128] = {0};
    put32(w, 1); put32(w + 16, 0x10 | 3 << 16); put32(w + 44, 72);
    put32(w + 72, 1); put32(w + 76, 1); put32(w + 80, 100); put32(w + 84, 108);
    put32(w + 88, 2); put32(w + 92, 116);
    put32(w + 104, 2 << 16); put32(w + 112, 2 << 16); put32(w + 116, 2 << 16);
    check(xgModelMorphsInside(w, 120, 0) == 1, "(p) lists up to the data's end");
    check(xgModelMorphsInside(w, 119, 0) == 0, "(p) last list a byte past the data refused");
    put32(w + 104, 3 << 16);
    check(xgModelMorphsInside(w, 120, 0) == 0, "(p) position of vertex 3 of 3 refused");
    put32(w + 104, 0xFFFF0000u);
    check(xgModelMorphsInside(w, 120, 0) == 0, "(p) position of vertex -1 refused");
    put32(w + 104, 2 << 16);
    put32(w + 112, 3 << 16);
    check(xgModelMorphsInside(w, 120, 0) == 0, "(p) normal of vertex 3 of 3 refused");
    put32(w + 16, 3 << 16);
    check(xgModelMorphsInside(w, 120, 0) == 1, "(p) normals not followed in a part without them");
    put32(w + 16, 0x10 | 3 << 16);
    put32(w + 112, 2 << 16);
    put32(w + 116, 3 << 16);
    check(xgModelMorphsInside(w, 120, 0) == 0, "(p) vertex 3 of 3 to restore refused");
    put32(w + 116, 2 << 16);
    put32(w + 76, 0xFFFFFFFFu);
    check(xgModelMorphsInside(w, 120, 0) == 0, "(p) list count -1 refused");
    put32(w + 76, 1);
    put32(w + 80, 0x7FFFFFF0);
    check(xgModelMorphsInside(w, 120, 0) == 0, "(p) list near 2^31 refused");
    put32(w + 76, 0);
    check(xgModelMorphsInside(w, 120, 0) == 1, "(p) empty list, whatever its offset");
    put32(w + 76, 1);
    put32(w + 80, 100);
    put32(w + 44, 0);
    check(xgModelMorphsInside(w, 120, 0) == 1, "(p) no dynamic table");
    put32(w + 44, 72);

    /* (q) A Gear model bundle's bones at 36, its archive of two parts at 20: geometry 0, none and 1, then the id 2 at 48
     * that ends the table, up to the data's end at 50. Then the data cut short, and one word at a time changed. Last, the
     * data ending at 48, after three bones without geometry. */
    uint8_t r[64] = {0};
    put32(r, 4); put32(r + 8, 20); put32(r + 12, 36);
    put32(r + 20, 2);
    put32(r + 36, 0xFFFF0000u); put32(r + 40, 0xFFFF); put32(r + 44, 0x10001); put32(r + 48, 2);
    check(xgMechaBoneCount(r, 50) == 3, "(q) three bones, the end id up to the data's end");
    check(xgMechaBoneCount(r, 49) == 0, "(q) end id a byte past the data refused");
    put32(r + 36, 2);
    check(xgMechaBoneCount(r, 50) == 0, "(q) no bones");
    put32(r + 36, 0xFFFF0000u);
    put32(r + 48, 0xFFFE);
    check(xgMechaBoneCount(r, 50) == 3, "(q) end id 0xFFFE");
    put32(r + 48, 1);
    check(xgMechaBoneCount(r, 50) == 0, "(q) part 1 last, no end id refused");
    put32(r + 48, 0xFFFF);
    check(xgMechaBoneCount(r, 50) == 0, "(q) no geometry last, no end id refused");
    put32(r + 48, 2);
    put32(r + 12, 50);
    check(xgMechaBoneCount(r, 50) == 0, "(q) bones at the data's end refused");
    put32(r + 12, 36);
    put32(r + 20, 0); put32(r + 36, 0);
    check(xgMechaBoneCount(r, 50) == 0, "(q) no parts, id 0 ends the table");
    put32(r + 36, 0xFFFF); put32(r + 44, 0xFFFF);
    check(xgMechaBoneCount(r, 48) == 3, "(q) no parts, the data's end ends the table");
    put32(r + 20, 1);
    check(xgMechaBoneCount(r, 48) == 0, "(q) one part, the data's end does not");

    /* (r) A part of three vertices at 108 and one mesh block of four primitives at 72, its display list at 132: a texture
     * page word, a CLUT word, then type 1's four entries of 8 bytes, ending at 172. The copy the game reads is 16 bytes
     * longer than the data. Then the data cut short, for types 1, 0 (4 bytes, no words skipped) and 9 (12 bytes), and one
     * word at a time changed. */
    uint8_t x[256] = {0};
    put32(x, 1); put32(x + 16, 3 << 16); put32(x + 20, 4 | 1 << 16);
    put32(x + 24, 108); put32(x + 28, 108); put32(x + 32, 72); put32(x + 36, 132);
    put32(x + 72, 1 | 4 << 16);
    put32(x + 132, 0xC4000000u); put32(x + 136, 0xC8000000u);
    check(xgModelPartInside(x, 172, 0) == 1, "(r) display list up to the data's end");
    check(xgModelPartInside(x, 156, 0) == 1, "(r) display list up to the copy's end");
    check(xgModelPartInside(x, 155, 0) == 0, "(r) display list a byte past the copy refused");
    put32(x + 72, 4 << 16);
    check(xgModelPartInside(x, 132, 0) == 1, "(r) type 0 up to the copy's end");
    check(xgModelPartInside(x, 131, 0) == 0, "(r) type 0 a byte past the copy refused");
    put32(x + 72, 9 | 4 << 16);
    check(xgModelPartInside(x, 172, 0) == 1, "(r) type 9 up to the copy's end");
    check(xgModelPartInside(x, 171, 0) == 0, "(r) type 9 a byte past the copy refused");
    put32(x + 72, 1 | 4 << 16);
    put32(x + 36, 0x7FFFFFF0);
    check(xgModelPartInside(x, 172, 0) == 0, "(r) display list near 2^31 refused");
    put32(x + 72, 16 | 4 << 16);
    check(xgModelPartInside(x, 172, 0) == 1, "(r) type 16 reads no display list, whatever its offset");
    put32(x + 72, 1 | 4 << 16);
    put32(x + 36, 0xFFFFFFF8u);
    check(xgModelPartInside(x, 172, 0) == 0, "(r) display list's offset does not wrap");
    put32(x + 36, 132);
    put32(x + 24, 164);
    check(xgModelPartInside(x, 172, 0) == 1, "(r) vertices up to the copy's end");
    put32(x + 24, 165);
    check(xgModelPartInside(x, 172, 0) == 0, "(r) vertices a byte past the copy refused");
    put32(x + 24, 0xFFFFFFF0u);
    check(xgModelPartInside(x, 172, 0) == 0, "(r) vertices' offset does not wrap");
    put32(x + 24, 0x7FFFFFF0);
    put32(x + 16, 0);
    check(xgModelPartInside(x, 172, 0) == 1, "(r) no vertices, whatever their offset");
    put32(x + 24, 108);
    put32(x + 16, 3 << 16);

    /* (s) A Battling fighter's file for a load at B: its skeleton at 40 (bone 0 of the root with part 0, bone 1 of bone 0
     * without one) and an archive of one part at 76, ending at 148. Then the data cut short, and one bone or one word of
     * the archive at a time changed. Last, a base that puts the skeleton at address 0. */
    const uint32_t B = 0x80100000u;
    uint8_t y[160] = {0};
    put32(y, B + 40); put32(y + 4, B + 76); put32(y + 28, B);
    put32(y + 40, 2); put32(y + 44, 0xFFFF); put32(y + 60, 0xFFFF0000u);
    put32(y + 76, 1);
    check(xgBattlingSkeletonCheck(y, 148) == 1, "(s) two bones, the archive up to the data's end");
    check(xgBattlingSkeletonCheck(y, 147) == 0, "(s) archive's part a byte past the data refused");
    put32(y + 60, 0xFFFFFFFFu);
    check(xgBattlingSkeletonCheck(y, 148) == 1, "(s) two bones of the root");
    put32(y + 60, 0xFFFF0001u);
    check(xgBattlingSkeletonCheck(y, 148) == 0, "(s) bone 1 its own parent refused");
    put32(y + 60, 0xFFFF0000u);
    put32(y + 44, 1);
    check(xgBattlingSkeletonCheck(y, 148) == 0, "(s) later parent refused");
    put32(y + 44, 0xFFFF);
    put32(y + 60, 0xFFFFFFFEu);
    check(xgBattlingSkeletonCheck(y, 148) == 0, "(s) parent -2 refused");
    put32(y + 60, 0);
    check(xgBattlingSkeletonCheck(y, 148) == 1, "(s) part 0 used twice");
    put32(y + 60, 0xFFFF0000u);
    put32(y + 44, 0x1FFFF);
    check(xgBattlingSkeletonCheck(y, 148) == 0, "(s) part 1 of 1 refused");
    put32(y + 44, 0xFFFEFFFFu);
    check(xgBattlingSkeletonCheck(y, 148) == 0, "(s) part -2 refused");
    put32(y + 44, 0xFFFF);
    put32(y + 96, 1 << 16); put32(y + 108, 72);
    check(xgBattlingSkeletonCheck(y, 148) == 0, "(s) mesh block past the data's end refused");
    put32(y + 96, 0); put32(y + 108, 0);
    put32(y + 80, 1);
    check(xgBattlingSkeletonCheck(y, 148) == 0, "(s) relocated flag refused");
    put32(y + 80, 0);
    put32(y, 0); put32(y + 4, 36); put32(y + 28, 0xFFFFFFD8u);
    check(xgBattlingSkeletonCheck(y, 148) == 0, "(s) skeleton at address 0 refused");
    put32(y, B + 40); put32(y + 4, B + 76); put32(y + 28, B);

    /* (t) A Battling fighter's file for a load at B: its texture block at 40, one 2 x 2 record at 48, ending at 72. Then the
     * data cut short, and one word at a time changed. Last, a count of two: a 2 x 2 record at 52, the second at its end, 76,
     * where the data ends too. */
    uint8_t z[80] = {0};
    put32(z + 12, B + 40); put32(z + 28, B);
    put32(z + 40, 1); put32(z + 44, 8); put32(z + 48, 0x1100); put32(z + 60, 2 | 2 << 16);
    check(xgBattlingTextureCheck(z, 72) == 1, "(t) one record up to the data's end");
    check(xgBattlingTextureCheck(z, 71) == 0, "(t) picture a byte past the data refused");
    check(xgBattlingTextureCheck(z, 52) == 0, "(t) record cut short after its tag refused");
    put32(z + 48, 0x1101);
    check(xgBattlingTextureCheck(z, 72) == 1, "(t) CLUT record");
    put32(z + 48, 0x1102);
    check(xgBattlingTextureCheck(z, 52) == 1, "(t) another tag ends the walk");
    put32(z + 48, 0x1100);
    put32(z + 12, 0);
    check(xgBattlingTextureCheck(z, 72) == 1, "(t) no texture block");
    put32(z + 12, B + 72);
    check(xgBattlingTextureCheck(z, 72) == 1, "(t) texture block at the data's end");
    put32(z + 12, B + 73);
    check(xgBattlingTextureCheck(z, 72) == 0, "(t) texture block past the data's end refused");
    put32(z + 12, B + 40);
    put32(z + 40, 0xFFFFFFFFu);
    check(xgBattlingTextureCheck(z, 72) == 1, "(t) count -1, no records");
    put32(z + 40, 0x40000000);
    check(xgBattlingTextureCheck(z, 72) == 0, "(t) 2^30 records refused");
    put32(z + 40, 1);
    put32(z + 60, 0xFFFFFFFFu);
    check(xgBattlingTextureCheck(z, 64) == 1, "(t) picture of -1 x -1 has no pixels");
    put32(z + 40, 2); put32(z + 52, 0x1100); put32(z + 60, 0); put32(z + 64, 2 | 2 << 16);
    check(xgBattlingTextureCheck(z, 76) == 1, "(t) second record at the data's end");
    check(xgBattlingTextureCheck(z, 75) == 0, "(t) first of two pictures a byte past the data refused");

    /* (u) A Battling fighter's file for a load at B: its skeleton of two bones at 40, its table of one animation at 44, the
     * animation at 52 (one frame, one channel and one track), the channel's record at 60 (type 3, bone 1) and the track's
     * at 64 (type 8 with bit 7 set, bone 0), ending at 68. Then the data cut short, and one word at a time changed. */
    uint8_t u[80] = {0};
    put32(u, B + 40); put32(u + 8, B + 44); put32(u + 28, B);
    put32(u + 40, 2);
    put32(u + 44, 1); put32(u + 48, B + 52);
    put32(u + 52, 1); put32(u + 56, 0x10001); put32(u + 60, 0x103); put32(u + 64, 0x100088);
    check(xgBattlingAnimCheck(u, 68, 0) == 1, "(u) a channel and a track up to the data's end");
    check(xgBattlingAnimCheck(u, 67, 0) == 0, "(u) track's record a byte past the data refused");
    put32(u + 60, 0x203);
    check(xgBattlingAnimCheck(u, 68, 0) == 0, "(u) channel of bone 2 of 2 refused");
    put32(u + 60, 0x103);
    put32(u + 64, 0x100288);
    check(xgBattlingAnimCheck(u, 68, 0) == 0, "(u) track of bone 2 of 2 refused");
    put32(u + 64, 0x100088);
    put32(u + 60, 0x102);
    check(xgBattlingAnimCheck(u, 68, 0) == 0, "(u) type 2 refused");
    put32(u + 60, 0x109);
    check(xgBattlingAnimCheck(u, 68, 0) == 0, "(u) type 9 refused");
    put32(u + 60, 0x103);
    put32(u + 56, 0x1FFFF);
    check(xgBattlingAnimCheck(u, 68, 0) == 0, "(u) channel count -1 refused");
    put32(u + 56, 0xFFFF0001u);
    check(xgBattlingAnimCheck(u, 68, 0) == 0, "(u) track count -1 refused");
    put32(u + 56, 0x10001);
    put32(u + 48, 0);
    check(xgBattlingAnimCheck(u, 68, 0) == 1, "(u) no animation");
    put32(u + 48, B + 61);
    check(xgBattlingAnimCheck(u, 68, 0) == 0, "(u) header a byte past the data refused");
    put32(u + 48, B - 4);
    check(xgBattlingAnimCheck(u, 68, 0) == 0, "(u) animation before the data refused");
    put32(u + 48, B + 52);
    put32(u + 52, 0xFFFF);
    check(xgBattlingAnimCheck(u, 68, 0) == 1, "(u) frame count -1 not judged");
    put32(u + 52, 1);
    put32(u + 56, 0);
    check(xgBattlingAnimCheck(u, 60, 0) == 1, "(u) no channels or tracks, the header up to the data's end");
    check(xgBattlingAnimCheck(u, 59, 0) == 0, "(u) header cut short refused");
    put32(u + 56, 0x10001);

    /* (v) A Battling fighter's file for a load at B: its table of one animation at 40, the animation at 48 (no channels, one
     * track), the track's record at 56, its keys 12 bytes into the animation, at 60: a step (05), a step of two bytes (C0 10)
     * and a hold of 2 more frames (82), five frames up to the data's end at 64. Then more frames than that, which read the
     * copy's 16 zero bytes one a frame, other counts and offsets, and the data cut short. */
    uint8_t vk[64] = {0};
    put32(vk + 8, B + 40); put32(vk + 28, B);
    put32(vk + 40, 1); put32(vk + 44, B + 48);
    put32(vk + 48, 5); put32(vk + 52, 0x10000); put32(vk + 56, 0xC0003); put32(vk + 60, 0x8210C005u);
    check(xgBattlingKeysCheck(vk, 64, 0) == 1, "(v) keys up to the data's end");
    put32(vk + 48, 21);
    check(xgBattlingKeysCheck(vk, 64, 0) == 1, "(v) keys up to the end of the 16 zero bytes");
    put32(vk + 48, 22);
    check(xgBattlingKeysCheck(vk, 64, 0) == 0, "(v) keys a byte past the zero bytes refused");
    put32(vk + 48, 32767);
    check(xgBattlingKeysCheck(vk, 64, 0) == 0, "(v) 32767 frames refused");
    put32(vk + 56, 0xFFFF0003u);
    put32(vk + 48, 0);
    check(xgBattlingKeysCheck(vk, 64, 0) == 1, "(v) keys far past the data, no frame reads them");
    put32(vk + 48, 1);
    check(xgBattlingKeysCheck(vk, 64, 0) == 0, "(v) keys far past the data refused");
    put32(vk + 48, 0xFFFF);
    check(xgBattlingKeysCheck(vk, 64, 0) == 1, "(v) frame count -1 reads no keys");
    put32(vk + 56, 0xC0003);
    put32(vk + 44, 0);
    put32(vk + 48, 5);
    check(xgBattlingKeysCheck(vk, 64, 0) == 1, "(v) no animation");
    /* A hold of 63 more frames in the data's last byte: the bytes after it are not the array's but zeros. */
    put32(vk + 44, B + 48);
    vk[60] = 0xBF;
    put32(vk + 48, 64);
    check(xgBattlingKeysCheck(vk, 61, 0) == 1, "(v) a hold of 64 frames in the last byte");
    put32(vk + 48, 80);
    check(xgBattlingKeysCheck(vk, 61, 0) == 1, "(v) bytes past the data read as 0");
    put32(vk + 48, 81);
    check(xgBattlingKeysCheck(vk, 61, 0) == 0, "(v) keys a byte past the zero bytes after a hold refused");
    put32(vk + 48, 0);
    check(xgBattlingKeysCheck(vk, 59, 0) == 0, "(v) track's record a byte past the data refused");

    /* (w) A part of three vertices at 84 and three normals at 108, one mesh block of one primitive at 72: type 2 of the
     * vertices 0, 1 and 2, its fourth index 3. The copy the game reads is 16 bytes longer than the data. Then the data cut
     * short, for types 2, 0 (no normals) and 10 (four corners), and one or two words at a time changed. */
    uint8_t mi[256] = {0};
    put32(mi, 1); put32(mi + 16, 3 << 16); put32(mi + 20, 1 | 1 << 16);
    put32(mi + 24, 84); put32(mi + 28, 108); put32(mi + 32, 72);
    put32(mi + 72, 2 | 1 << 16); put32(mi + 76, 0 | 1 << 16); put32(mi + 80, 2 | 3 << 16);
    check(xgModelIndicesInside(mi, 116, 0) == 1, "(w) type 2's normals up to the copy's end");
    check(xgModelIndicesInside(mi, 115, 0) == 0, "(w) type 2's normals a byte past the copy refused");
    put32(mi + 72, 1 << 16);
    check(xgModelIndicesInside(mi, 92, 0) == 1, "(w) type 0's vertices up to the copy's end");
    check(xgModelIndicesInside(mi, 91, 0) == 0, "(w) type 0's vertices a byte past the copy refused");
    put32(mi + 72, 10 | 1 << 16);
    check(xgModelIndicesInside(mi, 124, 0) == 1, "(w) type 10's fourth normal up to the copy's end");
    check(xgModelIndicesInside(mi, 123, 0) == 0, "(w) type 10's fourth normal a byte past the copy refused");
    put32(mi + 72, 2 | 1 << 16);
    put32(mi + 28, 0x7FFFFFF0);
    check(xgModelIndicesInside(mi, 132, 0) == 0, "(w) normals near 2^31 refused");
    put32(mi + 72, 1 << 16);
    check(xgModelIndicesInside(mi, 132, 0) == 1, "(w) type 0 reads no normals, whatever their offset");
    put32(mi + 72, 16 | 1 << 16);
    check(xgModelIndicesInside(mi, 132, 0) == 0, "(w) type 16's normals near 2^31 refused");
    put32(mi + 72, 2 | 1 << 16);
    put32(mi + 28, 108);
    put32(mi + 24, 0x7FFFFFF0);
    put32(mi + 16, 0);
    check(xgModelIndicesInside(mi, 132, 0) == 0, "(w) vertices near 2^31 of a part that counts none refused");
    put32(mi + 16, 3 << 16);
    put32(mi + 24, 0xFFFFFFF8u);
    check(xgModelIndicesInside(mi, 132, 0) == 0, "(w) vertices' offset does not wrap");
    put32(mi + 24, 84);
    put32(mi + 76, 0xFFFF | 1 << 16);
    check(xgModelIndicesInside(mi, 132, 0) == 0, "(w) index -1 refused");
    put32(mi + 76, 0 | 1 << 16);
    put32(mi + 80, 2 | 0x7FFF << 16);
    check(xgModelIndicesInside(mi, 132, 0) == 1, "(w) a triangle's fourth index is not read");
    put32(mi + 80, 2 | 3 << 16);
    put32(mi + 72, 2);
    put32(mi + 24, 0x7FFFFFF0);
    put32(mi + 28, 0x7FFFFFF0);
    check(xgModelIndicesInside(mi, 132, 0) == 1, "(w) no primitives, whatever the offsets");
    put32(mi + 72, 2 | 1 << 16);
    put32(mi + 24, 84);
    put32(mi + 28, 108);

    /* (x) The Gear animation file of (j), as a model's own: its animations' table holds the keyframe slot and one program,
     * its sound table one entry. Then the data cut short, and one or two words at a time changed. */
    uint8_t an[40] = {0};
    put32(an, 2); put32(an + 4, 12); put32(an + 8, 32);
    put32(an + 12, 2); put32(an + 16, 12); put32(an + 20, 28);
    put32(an + 24, 1); put32(an + 28, 20);
    put32(an + 32, 1); put32(an + 36, 12);
    check(xgMechaAnimStarts(an, 40) == 1, "(x) one program");
    check(xgMechaAnimStarts(an, 39) == 0, "(x) sound table a byte past the data refused");
    put32(an + 12, 1);
    check(xgMechaAnimStarts(an, 40) == 0, "(x) no program before a sound refused");
    check(xgMechaAnimCheck(an, 40) == 1, "(x) no program, still an animation file");
    put32(an + 32, 0);
    check(xgMechaAnimStarts(an, 40) == 1, "(x) no program, no sounds");
    put32(an + 32, 1);
    put32(an + 8, 40);
    check(xgMechaAnimStarts(an, 40) == 1, "(x) no program, empty sound table at the data's end");
    put32(an + 8, 32);
    put32(an + 12, 3);
    check(xgMechaAnimStarts(an, 40) == 1, "(x) two programs");
    put32(an + 12, 0);
    check(xgMechaAnimStarts(an, 40) == 0, "(x) no keyframe table refused");
    put32(an + 12, 2);
    put32(an, 1);
    check(xgMechaAnimStarts(an, 40) == 0, "(x) one table refused");
    put32(an, 2);

    /* (y) The file of (x), one program and one sound, by program id. Then the data cut short, and the sounds' count or the
     * animations' changed: an id just past the last program is fine only without sounds. */
    check(xgMechaProgramThere(an, 40, 0) == 1, "(y) the one program");
    check(xgMechaProgramThere(an, 40, 1) == 0, "(y) id past the program, before a sound, refused");
    check(xgMechaProgramThere(an, 40, 0x4F) == 0, "(y) id 0x4F refused");
    check(xgMechaProgramThere(an, 40, -1) == 0, "(y) id -1 refused");
    check(xgMechaProgramThere(an, 39, 0) == 0, "(y) sound table a byte past the data refused");
    put32(an + 32, 0);
    check(xgMechaProgramThere(an, 40, 1) == 1, "(y) id past the program, no sounds");
    check(xgMechaProgramThere(an, 40, 2) == 0, "(y) id two past the program, no sounds, refused");
    put32(an + 32, 1);
    put32(an + 12, 3);
    check(xgMechaProgramThere(an, 40, 1) == 1, "(y) second of two programs");
    check(xgMechaProgramThere(an, 40, 2) == 0, "(y) id past two programs refused");
    put32(an + 12, 1);
    check(xgMechaProgramThere(an, 40, 0) == 0, "(y) no program before a sound refused");
    put32(an + 12, 2);

    /* (z) A world map archive of 0xC0 bytes: its locations at 0x40, the four lists' offsets 8 bytes into them, at 0x48, and
     * the text bank at 0xA0. Then one offset at a time moved up to the data's end, a byte past it, and to where its sum is
     * 2^32 or more. */
    uint8_t wm[0xC0] = {0};
    uint32_t text = 0, lists[4] = {0};
    put32(wm + 4, 0x40); put32(wm + 0x1C, 0xA0); put32(wm + 0x44, 8);
    put32(wm + 0x48, 0x18); put32(wm + 0x4C, 0x28); put32(wm + 0x50, 0x38); put32(wm + 0x54, 0x48);
    check(xgWorldExitLists(wm, 0xC0, &text, lists) == 1 && text == 0xA0, "(z) text bank");
    check(lists[0] == 0x58 && lists[1] == 0x68 && lists[2] == 0x78 && lists[3] == 0x88, "(z) four lists");
    put32(wm + 0x1C, 0xB8);
    check(xgWorldExitLists(wm, 0xC0, &text, lists) == 1 && text == 0xB8, "(z) text bank 8 bytes before the data's end");
    put32(wm + 0x1C, 0xB9);
    check(xgWorldExitLists(wm, 0xC0, &text, lists) == 0, "(z) text bank 7 bytes before the data's end refused");
    put32(wm + 0x1C, 0xFFFFFFF8u);
    check(xgWorldExitLists(wm, 0xC0, &text, lists) == 0, "(z) text bank's offset does not wrap");
    put32(wm + 0x1C, 0xA0);
    put32(wm + 4, 0xB9);
    check(xgWorldExitLists(wm, 0xC0, &text, lists) == 0, "(z) locations 7 bytes before the data's end refused");
    put32(wm + 4, 0xFFFFFFF8u);
    check(xgWorldExitLists(wm, 0xC0, &text, lists) == 0, "(z) locations' offset does not wrap");
    put32(wm + 4, 0x40);
    put32(wm + 0x44, 0x70);
    check(xgWorldExitLists(wm, 0xC0, &text, lists) == 1, "(z) lists' offsets up to the data's end");
    put32(wm + 0x44, 0x71);
    check(xgWorldExitLists(wm, 0xC0, &text, lists) == 0, "(z) lists' offsets a byte past the data refused");
    put32(wm + 0x44, 0xFFFFFFB0u);
    check(xgWorldExitLists(wm, 0xC0, &text, lists) == 0, "(z) lists' offsets' place does not wrap");
    put32(wm + 0x44, 8);
    put32(wm + 0x48, 0x70);
    check(xgWorldExitLists(wm, 0xC0, &text, lists) == 1 && lists[0] == 0xB0, "(z) one exit up to the data's end");
    put32(wm + 0x48, 0x71);
    check(xgWorldExitLists(wm, 0xC0, &text, lists) == 1 && lists[0] == 0xC0, "(z) exit a byte past the data: no list");
    put32(wm + 0x48, 0xFFFFFFB0u);
    check(xgWorldExitLists(wm, 0xC0, &text, lists) == 1 && lists[0] == 0xC0, "(z) list 16 bytes before 2^32: no list");
    put32(wm + 0x48, 0xFFFFFFF0u);
    check(xgWorldExitLists(wm, 0xC0, &text, lists) == 1 && lists[0] == 0x30, "(z) list before the locations");
    put32(wm + 0x48, 0x18);
    check(xgWorldExitLists(wm, 0x2F, &text, lists) == 0, "(z) header cut short refused");

    printf("bundles: %d checks passed\n", checks);
    return 0;
}
