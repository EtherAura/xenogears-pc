/* The LZSS decoder (decompress, pcLzssWhole, mallocAndDecompress) on hand-built streams: literals, overlapping
 * references, references before the output, reads past the source's heap block, and truncated input. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../lzss.c"

static int checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

/* Stubs: only what lzss.c links against. */
int pcGameTextOn;
static u8* heapEnd;      /* pcHeapBlockEnd's answer: NULL is "not in the heap" */
static u8* textMember;   /* pcGameTextMember's answer */
static int textCalls, wordCalls, allocCalls;
static s32 allocSize, allocFlags;
static u8* allocResult;
u8* pcHeapBlockEnd(const void* p) { (void)p; return heapEnd; }
s32 pcHeapRequestBytes(s32 size) { return size; }
u8* pcGameTextMember(void* src, s32 flags) { (void)src; (void)flags; textCalls++; return textMember; }
unsigned char* pcWordPicturesMember(void* src, int flags) { (void)src; (void)flags; wordCalls++; return NULL; }
void* allocateHeap(s32 size, s32 flags) { allocCalls++; allocSize = size; allocFlags = flags; return allocResult; }

#define FILL 0xEE
static u8 out[64];

/* dst = out + at, out pre-filled with FILL */
static u8* reset(int at) {
    memset(out, FILL, sizeof(out));
    return out + at;
}

static int untouched(const u8* from, const u8* to) {
    for (; from < to; from++) {
        if (*from != FILL) return 0;
    }
    return 1;
}

static void literals(void) {
    static u8 s[] = { 8, 0, 0, 0, 0x00, 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H' };
    u8* d = reset(8);
    heapEnd = NULL;
    decompress(s, d);
    CHECK(memcmp(d, "ABCDEFGH", 8) == 0);
    CHECK(untouched(out, d));
    CHECK(untouched(d + 8, out + sizeof(out)));
}

static void overlap(void) {
    /* literal 'X', then offset 1 length 5 (b1 = 2 << 4): XXXXXX, then six literals */
    static u8 s[] = { 12, 0, 0, 0, 0x02, 'X', 0x01, 0x20, 'a', 'b', 'c', 'd', 'e', 'f' };
    /* 'a', 'b', then offset 2 length 6 repeats "ab" three times, then five literals */
    static u8 s2[] = { 13, 0, 0, 0, 0x04, 'a', 'b', 0x02, 0x30, 'c', 'd', 'e', 'f', 'g' };
    u8* d = reset(8);
    heapEnd = NULL;
    decompress(s, d);
    CHECK(memcmp(d, "XXXXXXabcdef", 12) == 0);
    CHECK(untouched(out, d) && untouched(d + 12, out + sizeof(out)));
    d = reset(8);
    decompress(s2, d);
    CHECK(memcmp(d, "ababababcdefg", 13) == 0);
    CHECK(untouched(out, d) && untouched(d + 13, out + sizeof(out)));
}

static void beforeDst(void) {
    /* offset 3 length 3 from the start: all before dst, then seven literals */
    static u8 s[] = { 10, 0, 0, 0, 0x01, 0x03, 0x00, 'a', 'b', 'c', 'd', 'e', 'f', 'g' };
    /* 'A', 'B', then offset 4 length 4: two bytes before dst, then 'A', 'B'; then five literals */
    static u8 s2[] = { 11, 0, 0, 0, 0x04, 'A', 'B', 0x04, 0x10, 'c', 'd', 'e', 'f', 'g' };
    static const u8 want[10] = { 0, 0, 0, 'a', 'b', 'c', 'd', 'e', 'f', 'g' };
    static const u8 want2[11] = { 'A', 'B', 0, 0, 'A', 'B', 'c', 'd', 'e', 'f', 'g' };
    u8* d = reset(8);
    heapEnd = NULL;
    decompress(s, d);
    CHECK(memcmp(d, want, 10) == 0);
    CHECK(untouched(out, d)); /* the bytes before dst are read as zeros, never read or written */
    CHECK(untouched(d + 10, out + sizeof(out)));
    d = reset(8);
    decompress(s2, d);
    CHECK(memcmp(d, want2, 11) == 0);
    CHECK(untouched(out, d) && untouched(d + 11, out + sizeof(out)));
}

static void heapLimit(void) {
    /* 16 bytes: group 1 is eight literals, the block ends after the fourth; everything past it is 0xFF, so group 2's
     * flag would be eight references if it were read. */
    static u8 s[] = { 16, 0, 0, 0, 0x00, 1, 2, 3, 4, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                      0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    /* seven literals, then a reference whose second byte is past the block: offset 1, length 3 (not 0xF0's 18) */
    static u8 s2[] = { 10, 0, 0, 0, 0x80, 'a', 'b', 'c', 'd', 'e', 'f', 'g', 0x01, 0xF0, 0x77, 0x77 };
    static const u8 want[16] = { 1, 2, 3, 4 };
    u8* d = reset(8);
    heapEnd = s + 9;
    decompress(s, d);
    CHECK(memcmp(d, want, 16) == 0);
    CHECK(untouched(out, d) && untouched(d + 16, out + sizeof(out)));
    d = reset(8);
    heapEnd = s2 + 13;
    decompress(s2, d);
    CHECK(memcmp(d, "abcdefgggg", 10) == 0);
    CHECK(untouched(out, d) && untouched(d + 10, out + sizeof(out)));
    /* the same stream unbounded takes the 18-byte reference */
    d = reset(8);
    heapEnd = NULL;
    decompress(s2, d);
    CHECK(memcmp(d, "abcdefg", 7) == 0);
    {
        int i, gs = 0;
        for (i = 7; i < 25; i++) gs += d[i] == 'g';
        CHECK(gs == 18);
    }
    CHECK(untouched(d + 25, out + sizeof(out)));
}

static void whole(void) {
    static const u8 lit[] = { 8, 0, 0, 0, 0x00, 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H' };
    static const u8 ref[] = { 4, 0, 0, 0, 0x02, 'X', 0x01, 0x00 }; /* 'X', then offset 1 length 3 */
    static const u8 empty[] = { 0, 0, 0, 0 };
    CHECK(pcLzssWhole(lit, 0, 0) == 0);
    CHECK(pcLzssWhole(lit, 3, 0) == 0);
    CHECK(pcLzssWhole(lit, sizeof(lit), 9) == 0);         /* want < least */
    CHECK(pcLzssWhole(lit, sizeof(lit), 8) == 1);         /* want == least */
    CHECK(pcLzssWhole(lit, sizeof(lit), 0) == 1);         /* an exact stream */
    CHECK(pcLzssWhole(lit, sizeof(lit) - 1, 0) == 0);     /* the last literal cut off */
    CHECK(pcLzssWhole(lit, 4, 0) == 0);                   /* no flag byte */
    CHECK(pcLzssWhole(lit, 5, 0) == 0);                   /* a flag byte and no items */
    CHECK(pcLzssWhole(ref, sizeof(ref), 0) == 1);         /* ends mid-group on its declared size */
    CHECK(pcLzssWhole(ref, sizeof(ref) - 1, 0) == 0);     /* a back reference with one byte left */
    CHECK(pcLzssWhole(empty, sizeof(empty), 0) == 1);     /* nothing to decode */
    CHECK(pcLzssWhole(empty, sizeof(empty), 1) == 0);
}

static void malloced(void) {
    static u8 s[] = { 8, 0, 0, 0, 0x00, 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H' };
    static u8 member[4];
    u8* d = reset(8);
    heapEnd = NULL;
    pcGameTextOn = 0;
    textMember = NULL;
    allocResult = d;
    textCalls = wordCalls = allocCalls = 0;
    CHECK(mallocAndDecompress(s, 3) == d);
    CHECK(textCalls == 0 && wordCalls == 1 && allocCalls == 1);
    CHECK(allocSize == 8 && allocFlags == 3);
    CHECK(memcmp(d, "ABCDEFGH", 8) == 0 && untouched(d + 8, out + sizeof(out)));
    /* the text hook on, answering NULL: still allocated and decoded */
    d = reset(8);
    pcGameTextOn = 1;
    textCalls = wordCalls = allocCalls = 0;
    CHECK(mallocAndDecompress(s, 0) == d);
    CHECK(textCalls == 1 && wordCalls == 1 && allocCalls == 1);
    CHECK(memcmp(d, "ABCDEFGH", 8) == 0);
    /* the text hook answering: its picture, nothing allocated */
    textMember = member;
    textCalls = wordCalls = allocCalls = 0;
    CHECK(mallocAndDecompress(s, 0) == member);
    CHECK(textCalls == 1 && wordCalls == 0 && allocCalls == 0);
    textMember = NULL;
    pcGameTextOn = 0;
    /* the allocation failing: NULL, nothing decoded */
    d = reset(8);
    allocResult = NULL;
    allocCalls = 0;
    CHECK(mallocAndDecompress(s, 0) == NULL);
    CHECK(allocCalls == 1 && untouched(out, out + sizeof(out)));
}

int main(void) {
    literals();
    overlap();
    beforeDst();
    heapLimit();
    whole();
    malloced();
    printf("lzsstest: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
