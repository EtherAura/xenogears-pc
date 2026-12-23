/* The word pictures' table walk and merge (system/wordpictures.c, included whole; xg-xpcqp): sprite() gives only a
 * sprite that is whole, and merged() is the disc's table with the release's sprite wherever the two differ. The tables
 * are built here, each in a buffer of its exact size (a read past its end is one past the allocation's): no disc and
 * no game data. A malformed table is a good one, taken first, with one thing broken. */
#include "../wordpictures.c"

static int checks;
#include "test/check.h"

/* What pcWordPicturesRelease and pcWordPicturesMember call, for the linker alone: no check gets there. */
int gameplayModOnDisc(void) { return 0; }
int perfectWorksOriginalWords(void) { return 0; }
int gtCurrentDisc(void) { return 1; }
GtImage* gtRetailImage(int disc) {
    (void)disc;
    return NULL;
}
GtImage* gtImageOpen(const char* path, char* why, size_t size) {
    (void)path, (void)why, (void)size;
    return NULL;
}
void gtImageClose(GtImage* image) { (void)image; }
uint8_t* gtImageMember(GtImage* image, int dir, int file, int member, int* size) {
    (void)image, (void)dir, (void)file, (void)member, (void)size;
    return NULL;
}
uint8_t* gtLzss(const uint8_t* src, int size, int* outSize) {
    (void)src, (void)size, (void)outSize;
    return NULL;
}
const char* cdSwapPath(int which) {
    (void)which;
    return NULL;
}
int cdFindReleaseBeside(const char* image, const char* region, int disc, char* out, size_t size) {
    (void)image, (void)region, (void)disc, (void)out, (void)size;
    return 0;
}
void* allocateHeap(s32 size, s32 flags) {
    (void)size, (void)flags;
    return NULL;
}

/* ---- the tables ---------------------------------------------------------------------------- */

typedef struct {
    int n;             /* sprites */
    const int* pieces; /* each one's */
    int size;
    uint8_t* bytes; /* malloc'd, size bytes */
} Table;

static void put16(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
static void put32(uint8_t* p, uint32_t v) {
    put16(p, v);
    put16(p + 2, v >> 16);
}
static int get16(const uint8_t* p) { return p[0] + 256 * p[1]; }

/* The first `size` bytes of a table (NULL: zeros), malloc'd to that size. */
static uint8_t* copy(const uint8_t* bytes, int size) {
    uint8_t* p = malloc((size_t)size);
    if (size == 0) return p;
    if (p == NULL) {
        fprintf(stderr, "wordpicturestest: no memory\n");
        exit(1);
    }
    return bytes != NULL ? memcpy(p, bytes, (size_t)size) : memset(p, 0, (size_t)size);
}

/* The count and the offsets, up to a multiple of 4: an odd count leaves a halfword of padding. */
static int headSize(int n) { return 4 + 2 * (n + n % 2); }
static int length(const Table* t, int i) { return 4 + 0x1C * t->pieces[i]; }
static const uint8_t* bytesOf(const Table* t, int i) { return t->bytes + get16(t->bytes + 4 + 2 * i); }

/* n sprites one after the other, sprite i of pieces[i] pieces whose every byte is fill[i]. */
static Table build(int n, const int* pieces, const uint8_t* fill) {
    Table t = {n, pieces, headSize(n), NULL};
    for (int i = 0; i < n; i++) t.size += length(&t, i);
    t.bytes = copy(NULL, t.size);
    put32(t.bytes, (uint32_t)n);
    int at = headSize(n);
    for (int i = 0; i < n; i++) {
        put16(t.bytes + 4 + 2 * i, (uint32_t)at);
        put32(t.bytes + at, (uint32_t)pieces[i]);
        memset(t.bytes + at + 4, fill[i], (size_t)length(&t, i) - 4);
        at += length(&t, i);
    }
    return t;
}

/* ---- what the checks share ----------------------------------------------------------------- */

/* Whether merged() gives a table. */
static int merges(const uint8_t* mod, int modSize, const uint8_t* rel, int relSize, int battle) {
    int size = 0;
    uint8_t* out = merged(mod, modSize, rel, relSize, battle, &size);
    int given = out != NULL;
    free(out);
    return given;
}

/* A good table: sprite() gives every sprite's place and length, and merged() takes it as the disc's. */
static int checkGood(const Table* t, const Table* rel) {
    for (int i = 0; i < t->n; i++) {
        const uint8_t* at = NULL;
        CHECK(sprite(t->bytes, t->size, (uint32_t)i, &at) == length(t, i));
        CHECK(at == bytesOf(t, i));
    }
    CHECK(merges(t->bytes, t->size, rel->bytes, rel->size, 0));
    return 0;
}

/* A table of three whose last sprite alone is broken: sprite() refuses that one, and merged() the table. */
static int checkLastBroken(const uint8_t* bytes, int size, const Table* rel) {
    const uint8_t* at = NULL;
    CHECK(sprite(bytes, size, 0, &at) > 0);
    CHECK(sprite(bytes, size, 1, &at) > 0);
    CHECK(sprite(bytes, size, 2, &at) == 0);
    CHECK(!merges(bytes, size, rel->bytes, rel->size, 0));
    return 0;
}

/* merged()'s table, whole: from[i] says whose sprite i is, the disc's ('d') or the release's ('r'). The offsets are
 * multiples of 4, the first right after the head, each next one where the sprite before it ends. */
static int checkMerged(const Table* mod, const Table* rel, int battle, const char* from) {
    int size = 0, at = headSize(mod->n);
    uint8_t* out = merged(mod->bytes, mod->size, rel->bytes, rel->size, battle, &size);
    CHECK(out != NULL);
    int total = headSize(mod->n);
    for (int i = 0; i < mod->n; i++) total += length(from[i] == 'r' ? rel : mod, i);
    CHECK(size == total); /* before its bytes are read */
    CHECK(get16(out) == mod->n && get16(out + 2) == 0);
    for (int i = 0; i < mod->n; i++) {
        const Table* source = from[i] == 'r' ? rel : mod;
        CHECK(get16(out + 4 + 2 * i) == at);
        CHECK(at % 4 == 0);
        CHECK(!memcmp(out + at, bytesOf(source, i), (size_t)length(source, i)));
        at += length(source, i);
    }
    CHECK(at == size);
    free(out);
    return 0;
}

/* ---- the cases ----------------------------------------------------------------------------- */

/* The release's first sprite differs in all of these: a good disc's table merges, so a NULL is the broken part's. */
static int malformed(void) {
    static const int pieces[] = {1, 2, 1}, bare[] = {1, 2, 0};
    static const uint8_t discFill[] = {0x11, 0x22, 0x33}, releaseFill[] = {0x99, 0x22, 0x33};
    Table mod = build(3, pieces, discFill), rel = build(3, pieces, releaseFill);
    const uint8_t* at = NULL;
    uint8_t* bad;
    CHECK(checkGood(&mod, &rel) == 0);

    /* No sprites, in either table. */
    bad = copy(mod.bytes, mod.size);
    put32(bad, 0);
    CHECK(sprite(bad, mod.size, 0, &at) == 0);
    CHECK(!merges(bad, mod.size, rel.bytes, rel.size, 0));
    free(bad);
    bad = copy(rel.bytes, rel.size);
    put32(bad, 0);
    CHECK(!merges(mod.bytes, mod.size, bad, rel.size, 0));
    free(bad);

    /* Under 8 bytes, either table. */
    for (int size = 0; size < 8; size++) {
        bad = copy(mod.bytes, size);
        CHECK(sprite(bad, size, 0, &at) == 0);
        CHECK(!merges(bad, size, rel.bytes, rel.size, 0));
        free(bad);
        bad = copy(rel.bytes, size);
        CHECK(!merges(mod.bytes, mod.size, bad, size, 0));
        free(bad);
    }

    /* An index equal to the count: the third sprite is there, but the count is 2. */
    bad = copy(mod.bytes, mod.size);
    put32(bad, 2);
    CHECK(sprite(bad, mod.size, 1, &at) == length(&mod, 1));
    CHECK(sprite(bad, mod.size, 2, &at) == 0);

    /* A count past the offsets' end, asked for the first sprite whose offset lies past the table's end. (merged()
     * meets a sprite that is not whole before that one: with offsets up to the table's end no room is left for any.) */
    int past = (mod.size - 4) / 2;
    put32(bad, (uint32_t)past + 1);
    CHECK(sprite(bad, mod.size, (uint32_t)past, &at) == 0);
    CHECK(!merges(bad, mod.size, rel.bytes, rel.size, 0));
    free(bad);
    /* The same bound alone: six sprites, the last one's offset the last halfword of 16 bytes. It points at 4, four zero
     * bytes: a sprite of no pieces. Cut inside that halfword or before it, the table still holds the sprite. */
    static const uint8_t six[16] = {[0] = 6, [14] = 4};
    CHECK(sprite(six, 16, 5, &at) == 4 && at == six + 4);
    for (int size = 14; size < 16; size++) {
        CHECK(sprite(six, size, 5, &at) == 0); /* the halfword is there to read, past the size given */
        bad = copy(six, size);
        CHECK(sprite(bad, size, 5, &at) == 0);
        free(bad);
    }

    /* The offset's 4-byte header: a last sprite of no pieces ends the table with it. One byte less, or an offset 1 to 3
     * bytes on, and the header runs past the end; then the offset itself is at the end, and far past it. */
    Table tail = build(3, bare, discFill);
    CHECK(checkGood(&tail, &rel) == 0);
    bad = copy(tail.bytes, tail.size - 1);
    CHECK(checkLastBroken(bad, tail.size - 1, &rel) == 0);
    free(bad);
    const int offsets[] = {tail.size - 3, tail.size - 2, tail.size - 1, tail.size, 0xFFFF};
    for (size_t k = 0; k < sizeof offsets / sizeof offsets[0]; k++) {
        bad = copy(tail.bytes, tail.size);
        put16(bad + 4 + 2 * 2, (uint32_t)offsets[k]);
        CHECK(checkLastBroken(bad, tail.size, &rel) == 0);
        free(bad);
    }

    /* 256 pieces at most, in tables that hold every piece. */
    for (int n = 256; n <= 257; n++) {
        const int many[] = {1, 2, n};
        Table t = build(3, many, discFill);
        if (n == 256) CHECK(checkGood(&t, &rel) == 0);
        else CHECK(checkLastBroken(t.bytes, t.size, &rel) == 0);
        free(t.bytes);
    }
    /* A piece count whose bytes wrap around 32 bits to none: the header alone would fit. */
    bad = copy(tail.bytes, tail.size);
    put32(bad + tail.size - 4, 0x40000000);
    CHECK(checkLastBroken(bad, tail.size, &rel) == 0);
    free(bad);

    /* The last sprite ends where the table does; one byte less and it runs past the end. */
    CHECK(bytesOf(&mod, 2) + length(&mod, 2) == mod.bytes + mod.size);
    bad = copy(mod.bytes, mod.size - 1);
    CHECK(checkLastBroken(bad, mod.size - 1, &rel) == 0);
    free(bad);

    free(tail.bytes);
    free(mod.bytes);
    free(rel.bytes);
    return 0;
}

/* 4096 sprites at most, in tables that hold every sprite and stay far under 0xFFFF bytes. */
static int spriteLimit(void) {
    static const int none[4097], first[4097] = {1};
    static const uint8_t fill[4097];
    for (int n = 4096; n <= 4097; n++) {
        Table mod = build(n, none, fill), rel = build(n, first, fill);
        const uint8_t* at = NULL;
        CHECK(sprite(mod.bytes, mod.size, (uint32_t)n - 1, &at) == 4);
        CHECK(merges(mod.bytes, mod.size, rel.bytes, rel.size, 0) == (n == 4096));
        free(mod.bytes);
        free(rel.bytes);
    }
    return 0;
}

/* The release's sprite equal, larger, smaller, as long with other bytes, and equal again; an even and an odd count. */
static int differences(void) {
    static const int discPieces[] = {1, 3, 4, 2, 1}, releasePieces[] = {1, 5, 1, 2, 1};
    static const uint8_t discFill[] = {0x11, 0x12, 0x13, 0x14, 0x15}, releaseFill[] = {0x11, 0x92, 0x93, 0x94, 0x15};
    for (int n = 4; n <= 5; n++) {
        Table mod = build(n, discPieces, discFill), rel = build(n, releasePieces, releaseFill);
        CHECK(checkMerged(&mod, &rel, 0, "drrrd") == 0);

        /* The same table: nothing differs. One byte of the last sprite's does. */
        uint8_t* same = copy(mod.bytes, mod.size);
        CHECK(!merges(mod.bytes, mod.size, same, mod.size, 0));
        same[mod.size - 1] ^= 1;
        CHECK(merges(mod.bytes, mod.size, same, mod.size, 0));
        free(same);
        free(mod.bytes);
        free(rel.bytes);
    }
    return 0;
}

/* Where the release has no whole sprite, the disc's stays. */
static int missing(void) {
    static const int discPieces[] = {1, 2, 1, 3}, releasePieces[] = {2, 1, 3, 1};
    static const uint8_t discFill[] = {0x21, 0x22, 0x23, 0x24}, releaseFill[] = {0xA1, 0xA2, 0xA3, 0xA4};
    Table mod = build(4, discPieces, discFill), rel = build(4, releasePieces, releaseFill);
    CHECK(checkMerged(&mod, &rel, 0, "rrrr") == 0);

    Table fewer = build(2, releasePieces, releaseFill);
    CHECK(checkMerged(&mod, &fewer, 0, "rrdd") == 0);
    free(fewer.bytes);

    /* More sprites than the disc's table: the disc's count holds. */
    Table two = build(2, discPieces, discFill);
    CHECK(checkMerged(&two, &rel, 0, "rr") == 0);
    free(two.bytes);

    put16(rel.bytes + 4 + 2 * 1, 0xFFFF);
    CHECK(checkMerged(&mod, &rel, 0, "rdrr") == 0);
    free(mod.bytes);
    free(rel.bytes);
    return 0;
}

/* The battle's table keeps the sprites the button pictures' rules own; in the other tables no number is kept. */
static int battleSprites(void) {
    enum { SPRITES = 100 };
    static const int kept[] = {0, 1, 2, 3, 50, 51, 93, 94, 95, 96};
    int pieces[SPRITES];
    uint8_t discFill[SPRITES], releaseFill[SPRITES];
    char all[SPRITES], battle[SPRITES];
    for (int i = 0; i < SPRITES; i++) {
        pieces[i] = 1;
        discFill[i] = (uint8_t)i;
        releaseFill[i] = (uint8_t)(0x80 + i);
        all[i] = battle[i] = 'r';
    }
    for (size_t k = 0; k < sizeof kept / sizeof kept[0]; k++) battle[kept[k]] = 'd';
    Table mod = build(SPRITES, pieces, discFill), rel = build(SPRITES, pieces, releaseFill);
    CHECK(checkMerged(&mod, &rel, 0, all) == 0);
    CHECK(checkMerged(&mod, &rel, 1, battle) == 0);
    free(rel.bytes);

    /* Only the kept ones differ: nothing to change in the battle's. */
    memcpy(releaseFill, discFill, sizeof releaseFill);
    for (size_t k = 0; k < sizeof kept / sizeof kept[0]; k++) releaseFill[kept[k]] ^= 0x80;
    rel = build(SPRITES, pieces, releaseFill);
    CHECK(merges(mod.bytes, mod.size, rel.bytes, rel.size, 0));
    CHECK(!merges(mod.bytes, mod.size, rel.bytes, rel.size, 1));
    free(mod.bytes);
    free(rel.bytes);
    return 0;
}

/* A merge over 0xFFFF bytes, past what the halfword offsets reach, gives none. */
static int tooLarge(void) {
    static const int one[10] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
    static const int nine[10] = {256, 256, 256, 256, 256, 256, 256, 256, 256, 1};
    static const int ten[10] = {256, 256, 256, 256, 256, 256, 256, 256, 256, 256};
    static const uint8_t discFill[10] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    static const uint8_t releaseFill[10] = {0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A};
    const uint8_t* at = NULL;
    Table mod = build(10, one, discFill), rel = build(10, nine, releaseFill);
    CHECK(checkMerged(&mod, &rel, 0, "rrrrrrrrrr") == 0);
    free(rel.bytes);
    rel = build(10, ten, releaseFill);
    for (uint32_t i = 0; i < 10; i++) CHECK(sprite(rel.bytes, rel.size, i, &at) == 7172); /* whole, every one */
    CHECK(!merges(mod.bytes, mod.size, rel.bytes, rel.size, 0));
    free(mod.bytes);
    free(rel.bytes);

    /* The sizes next to the limit (always multiples of 4): 0xFFFC merges, 0x10000 does not. */
    static const int none[20], under[20] = {256, 256, 256, 256, 256, 256, 256, 256, 256, 32};
    static const int over[16] = {256, 256, 256, 256, 256, 256, 256, 256, 256, 33};
    static const uint8_t fill[20];
    mod = build(20, none, fill);
    rel = build(20, under, fill);
    CHECK(rel.size == 0xFFFC);
    CHECK(checkMerged(&mod, &rel, 0, "rrrrrrrrrrdddddddddd") == 0);
    free(mod.bytes);
    free(rel.bytes);
    mod = build(16, none, fill);
    rel = build(16, over, fill);
    CHECK(rel.size == 0x10000);
    for (uint32_t i = 0; i < 16; i++) CHECK(sprite(rel.bytes, rel.size, i, &at) > 0);
    CHECK(!merges(mod.bytes, mod.size, rel.bytes, rel.size, 0));
    free(mod.bytes);
    free(rel.bytes);
    return 0;
}

int main(void) {
    CHECK(malformed() == 0);
    CHECK(spriteLimit() == 0);
    CHECK(differences() == 0);
    CHECK(missing() == 0);
    CHECK(battleSprites() == 0);
    CHECK(tooLarge() == 0);
    printf("wordpicturestest: %d checks passed\n", checks);
    return 0;
}
