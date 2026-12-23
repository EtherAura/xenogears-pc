/* The offset bundle reader (files.c): xgBundleParse's bounds and xgBundleMember on synthetic bundles. */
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

    printf("bundles: %d checks passed\n", checks);
    return 0;
}
