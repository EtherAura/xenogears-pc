/* Read dialogue from three made-up images and packs. Keep the real field, table,
 * LZSS and font readers and give them sectors from memory. */
#define discRead readSector
#include "../gametext_disc.c"
#undef discRead
#include "../gametext.c"

static int checks;
#include "test/check.h"

GameState gameState;
u8 dpadButtonMapping[8];
u16 crossedBoxGlyph[12];
u32* getTextBundle(void) { return NULL; }

int cdBootDiscNumber(void) { return 1; }
const char* cdSwapPath(int which) { (void)which; return NULL; }
const char* regionalSourcePath(int disc) { (void)disc; return NULL; }
void regionalSetPackCaptionReader(RegionalPackCaption reader) { (void)reader; }
int gameplayModOnDisc(void) { return 0; }
int pcPadDialogSlot(int slot) { return slot == 5 ? 1 : -1; }

enum { DISC, OTHER, IMAGE, IMAGES, OWN = IMAGES };
enum { LEAD = 0xB8, GLYPHS = LEAD - 0x10 + 2, FONT_SECTORS = 3 };
enum { FONT, KERNEL = FONT_SECTORS, NAMES, ROOM, DIFFERENT, EXAMPLES, BAD_OFFSETS, SHARED, ORDERED, SECTORS };
struct CdDisc {
    uint8_t data[SECTORS * USER_SIZE];
};
static CdDisc discs[IMAGES];
static GtImage images[IMAGES];
static uint8_t gameFont[14 + 22 * GLYPHS];
u8* getFontData(void) { return gameFont; }

int readSector(CdDisc* disc, int lba, uint8_t* out) {
    if (lba < 0 || lba >= SECTORS) return 0;
    memcpy(out + USER_OFFSET, disc->data + lba * USER_SIZE, USER_SIZE);
    return 1;
}

static void put16(uint8_t* p, int value) {
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

/* A literal-only stream. All sizes and offsets fit in 16 bits. */
static void pack(uint8_t* dst, const uint8_t* src, int bytes) {
    put16(dst, bytes);
    dst[2] = dst[3] = 0;
    dst += 4;
    for (int i = 0; i < bytes; i++) {
        if (!(i % 8)) *dst++ = 0;
        *dst++ = src[i];
    }
}

static void fileAt(GtImage* im, int dir, int file, int lba) {
    put16(im->dirs + 2 * dir, 1);
    uint8_t* row = im->table + 7 * (file - 1);
    row[0] = (uint8_t)lba;
    put16(row + 3, lba == FONT ? FONT_SECTORS * USER_SIZE : USER_SIZE);
}

static void field(int which, int sector, const uint8_t* table, int size) {
    fileAt(&images[which], 4, 0xB8 + 2 * (sector - ROOM), sector);
    uint8_t* archive = discs[which].data + sector * USER_SIZE;
    uint8_t script = sector == DIFFERENT ? (uint8_t)which : 0;
    put16(archive + 0x10C + 5 * 4, 1);
    put16(archive + 0x130 + 5 * 4, 0x180);
    pack(archive + 0x180, &script, 1);
    put16(archive + 0x10C + 7 * 4, size);
    put16(archive + 0x130 + 7 * 4, 0x200);
    pack(archive + 0x200, table, size);
}

/* Entry 0 is the tail of entry 1. Entry 2 has no end code. Use exactly
 * the same bytes in a room and in bank 7. */
static const uint8_t shared[] = {
    2, 0, 0, 0, 17, 0, 16, 0, 19, 0, 0, 0, 0, 0, 0, 0, 0x11, 0x13, 0, 0x14
};

/* Besides the two-entry banks, a nested text, a self-reference, a
 * cut-off text, shared endings and the image's missing bank 25. */
static void makeKernel(int which) {
    uint8_t kernel[1024] = {0};
    put16(kernel, 53);
    int at = 54 * 4;
    for (int b = 0; b < 53; b++) {
        put16(kernel + (b + 1) * 4, at);
        if (b == 27) {
            for (int i = 0; i < 28; i++) kernel[at + 2 * i + 1] = (uint8_t)(0x10 + i);
            kernel[at + 2 * 16 + 1] = 0x93; /* page 1's zero in the extra narrow range */
            kernel[at + 2 * 28 + 1] = (uint8_t)(0x31 + which);
            kernel[at + 2 * 29] = LEAD;
            kernel[at + 2 * 29 + 1] = 2; /* past the font */
            kernel[at + 2 * 30] = LEAD; /* two-byte letter with a zero trail */
            at += 31 * 2;
        } else if (b == 4 || b == 5 || b == 6) {
            static const uint8_t nested[] = {0x11, 15, 6, 0, 0x13, 0};
            static const uint8_t cycle[] = {15, 3, 5, 0, 0};
            const uint8_t* text = b == 4 ? nested : cycle;
            int bytes = b == 4 ? sizeof nested : b == 5 ? sizeof cycle : 2;
            put16(kernel + at + 4, 6);
            memcpy(kernel + at + 6, text, bytes);
            at += 6 + bytes;
        } else if (b == 7) {
            memcpy(kernel + at, shared, sizeof shared);
            at += sizeof shared;
        } else if (b == 17 || b == 22 || b == 23 || b == 24 || (b == 25 && which != IMAGE) ||
                   b == 26 || b == 49 || b == 50 || b == 51) {
            uint8_t marker = (uint8_t)(0x10 + b % 32);
            uint8_t table[] = {1, 0, 0, 0, 8, 0, 10, 0, marker, 0, marker + 1, 0};
            memcpy(kernel + at, table, sizeof table);
            at += sizeof table;
        }
    }
    pack(discs[which].data + KERNEL * USER_SIZE, kernel, at);
    uint8_t* names = discs[which].data + NAMES * USER_SIZE;
    for (int i = 0; i < 31; i++) {
        uint8_t* p = names + 0x14 * i;
        if (i < 2) {
            put16(p, 30);
            p += 2;
        }
        put16(p, 28);
        if (which == IMAGE && i == 0) put16(p, 29); /* invalid second letter */
        if (which == IMAGE && i == 30) put16(p, 99); /* no such pair */
        put16(p + 2, 15);
    }
}

enum {
    TIMING, END_02, END_0D, BANKS, REFERENCE, MEMBERS, NUMBERS, BUTTONS, BOX, EMPTY,
    BANK_TAIL, BANK_WHOLE, BANK_NO_END, WIDTHS,
    BAD_ESCAPE, BAD_CONTROL, BAD_NUMBER, BAD_MEMBER, BAD_PLACE, BAD_BUTTON, NO_BANK, CYCLE,
    SHORT_BANK, SHORT_TEXT, SHORT_ESCAPE, BAD_GLYPH, SHORT_GLYPH, ENTRIES
};

/* Keep the lengths explicit. A zero may be an operand, and some of the
 * negative cases deliberately have no end code before the next entry. */
#define TEXT(...) {(const uint8_t[]){__VA_ARGS__}, sizeof((const uint8_t[]){__VA_ARGS__})}
static const struct {
    const uint8_t* text;
    int length;
} examples[ENTRIES] = {
    [TIMING] = TEXT(15, 0, 0, 15, 1, 3, 15, 0x0E, 0, 15, 0x0B, 0x11, 15, 0x0B, 0, 0x12),
    [END_02] = TEXT(0x12, 15, 2, 0, 0x13, 0),
    [END_0D] = TEXT(0x12, 15, 0x0D, 7, 0x13, 0),
    [BANKS] = TEXT(15, 3, 4, 0, 15, 6, 1, 15, 7, 0, 15, 8, 0, 0x14, 0),
    [REFERENCE] = TEXT(15, 4, 0),
    [MEMBERS] = TEXT(15, 5, 0x80, 15, 5, 0x81, 15, 5, 0x82, 15, 5, 30, 0),
    [NUMBERS] = TEXT(15, 9, 0, 15, 10, 1, 15, 12, 1, 15, 12, 2, 15, 9, 3, 0),
    [BUTTONS] = TEXT(15, 15, 0, 15, 15, 1, 0x12, 0),
    [BOX] = TEXT(0xFF, 0xFF, 0),
    [EMPTY] = TEXT(0),
    [BANK_TAIL] = TEXT(15, 3, 7, 0, 0),
    [BANK_WHOLE] = TEXT(15, 3, 7, 1, 0),
    [BANK_NO_END] = TEXT(15, 3, 7, 2, 0),
    [WIDTHS] = TEXT(0x92, 0x93, 0xB6, 0xB7, 15, 5, 2, 15, 10, 0, 0),
    [BAD_ESCAPE] = TEXT(0x10, 15, 0x10, 0),
    [BAD_CONTROL] = TEXT(4, 0),
    [BAD_NUMBER] = TEXT(15, 9, 4, 0),
    [BAD_MEMBER] = TEXT(15, 5, 31, 0),
    [BAD_PLACE] = TEXT(15, 5, 0x83, 0),
    [BAD_BUTTON] = TEXT(15, 15, 8, 0),
    [NO_BANK] = TEXT(15, 3, 0xFF, 0, 0),
    [CYCLE] = TEXT(15, 3, 5, 0, 0),
    [SHORT_BANK] = TEXT(15, 3, 6, 0, 0),
    [SHORT_TEXT] = TEXT(0x11),
    [SHORT_ESCAPE] = TEXT(0x11, 15, 3, 4),
    [BAD_GLYPH] = TEXT(LEAD, 2, 0),
    [SHORT_GLYPH] = TEXT(0x11, LEAD)
};
#undef TEXT

static void makeExamples(int which) {
    uint8_t table[512] = {0};
    put16(table, ENTRIES - 1);
    int at = 4 + ENTRIES * 4;
    for (int i = 0; i < ENTRIES; i++) {
        put16(table + 4 + i * 2, at);
        memcpy(table + at, examples[i].text, examples[i].length);
        at += examples[i].length;
    }
    field(which, EXAMPLES, table, at);
    put16(table + 6, at + 1);
    field(which, BAD_OFFSETS, table, at);
}

static int rowBits(int which, int code, int row) {
    if (which == IMAGE && code == 0x12) which = DISC; /* one unchanged picture */
    if (which == IMAGE && code == 0x14) which = OTHER;
    return (which + 1) * 0x1000 + (code - 0x10) * 16 + row;
}

static void makeImage(int which) {
    GtImage* im = &images[which];
    im->disc = &discs[which];
    im->info.entries = 256;
    im->info.disc = 1;
    strcpy(im->info.region, which == OTHER ? OTHER_REGION : THIS_REGION);
    fileAt(im, 1, 6, FONT);
    fileAt(im, 1, 7, KERNEL);
    fileAt(im, 0x10, 3, NAMES);
    makeKernel(which);
    makeExamples(which);
    uint8_t font[sizeof gameFont] = {0};
    put16(font + 2, 14);
    put16(font + 4, LEAD);
    put16(font + 6, (LEAD - 0x10) * 22);
    put16(font + 8, 8);
    put16(font + 12, 0x10);
    for (int g = 0; g < GLYPHS; g++)
        for (int row = 0; row < 11; row++)
            put16(font + 14 + 22 * g + row * 2, rowBits(which, 0x10 + g, row));
    pack(discs[which].data + FONT * USER_SIZE, font, sizeof font);
    if (which == DISC) memcpy(gameFont, font, sizeof font);
    uint8_t table[] = {0, 0, 0, 0, 8, 0, 6, 2, 0x11, 1, LEAD, 0, 2, 1, 0x12, 3, 0};
    table[8] += which;
    field(which, ROOM, table, sizeof table);
    field(which, DIFFERENT, table, sizeof table);
    field(which, SHARED, shared, sizeof shared);
    uint8_t ordered[sizeof shared];
    memcpy(ordered, shared, sizeof ordered);
    ordered[4] = 16;
    ordered[6] = 17;
    field(which, ORDERED, ordered, sizeof ordered);
}

static int pictureWidth(const SecondItem* item, int which, int code, unsigned character, int width) {
    if (item->kind != SECOND_LETTER || item->width != width) return 0;
    if (item->character != character) return 0;
    for (int row = 0; row < 11; row++)
        if (item->rows[row] != rowBits(which, code, row)) return 0;
    return 1;
}

static int picture(const SecondItem* item, int which, int code, unsigned character) {
    return pictureWidth(item, which, code, character, code - 0x10 < 8 ? 2 : 3);
}

static int glyph(const SecondItem* item, int which, int code) {
    int count, index = code - 0x10;
    const uint16_t* map = gtFontUnicode(gtImageRegion(&images[which]), &count);
    if (which == IMAGE && code != 0x12) return picture(item, IMAGE, code, 0);
    return picture(item, which, code, index < count ? map[index] : 0);
}

static int readings(void) {
    const char* names[] = {"disc", "other", "image"};
    SecondLine line;
    for (int i = 0; i < IMAGES; i++) {
        CHECK(gameTextSecondLine(names[i], 1, 0, 0, NULL, &line));
        CHECK(line.reason == SECOND_OK && line.count == 6);
        CHECK(glyph(line.items, i, 0x11 + i));
        CHECK(line.items[1].kind == SECOND_NEWLINE);
        CHECK(glyph(line.items + 2, i, LEAD));
        CHECK(line.items[3].kind == SECOND_WAIT);
        CHECK(glyph(line.items + 4, i, 0x12));
        CHECK(line.items[5].kind == SECOND_CLOSE);
    }
    CHECK(!gameTextSecondLine("unknown", 1, 0, 0, NULL, &line) && line.reason == SECOND_NO_SOURCE);
    CHECK(!gameTextSecondLine("pack:test", 1, 0, 0, NULL, &line) && line.reason == SECOND_NO_SOURCE);
    CHECK(!gameTextSecondLine("disc", 2, 0, 0, NULL, &line) && line.reason == SECOND_NO_SOURCE);
    CHECK(!gameTextSecondLine("other", 1, 1, 0, NULL, &line) && line.reason == SECOND_SCRIPTS_DIFFER);
    CHECK(!gameTextSecondLine("image", 1, 0, 1, NULL, &line) && line.reason == SECOND_NO_LINE);
    CHECK(!line.items && !line.count);
    return 0;
}

static int parts(void) {
    SecondLine line;
    int room = EXAMPLES - ROOM;
    CHECK(gameTextSecondLine("image", 1, room, TIMING, NULL, &line));
    CHECK(line.count == 1 && glyph(line.items, IMAGE, 0x11));
    for (int i = END_02; i <= END_0D; i++) {
        CHECK(gameTextSecondLine("other", 1, room, i, NULL, &line));
        CHECK(line.count == 2 && glyph(line.items, OTHER, 0x12) && line.items[1].kind == SECOND_CLOSE);
    }
    CHECK(gameTextSecondLine("image", 1, room, BANKS, NULL, &line));
    CHECK(line.count == 7);
    CHECK(glyph(line.items, IMAGE, 0x11));
    CHECK(glyph(line.items + 1, IMAGE, 0x27)); /* bank 23 inside bank 4 */
    CHECK(glyph(line.items + 2, IMAGE, 0x13));
    CHECK(glyph(line.items + 3, IMAGE, 0x28));
    CHECK(glyph(line.items + 4, IMAGE, 0x28));
    CHECK(glyph(line.items + 5, DISC, 0x29)); /* the image lacks bank 25 */
    CHECK(glyph(line.items + 6, IMAGE, 0x14));
    const int references[] = {0x27, 0x28, 0x22, 0x24, 0x23}; /* entry 1 of banks 22, 23, 17, 51, 50 */
    for (int i = 0; i < 5; i++) {
        SecondValues v = {.m80_stringRef = (int16_t)(i * 256 + 1)};
        CHECK(gameTextSecondLine("other", 1, room, REFERENCE, &v, &line));
        CHECK(line.count == 1 && glyph(line.items, OTHER, references[i]));
    }
    CHECK(gameTextSecondLine("other", 1, room, MEMBERS, NULL, &line));
    CHECK(line.count == 6);
    CHECK(glyph(line.items, OTHER, LEAD) && glyph(line.items + 1, OTHER, 0x32)); /* default */
    CHECK(glyph(line.items + 2, DISC, LEAD) && glyph(line.items + 3, DISC, 0x35)); /* renamed */
    CHECK(glyph(line.items + 4, OTHER, 0x2A)); /* empty slot: bank 26 */
    CHECK(glyph(line.items + 5, OTHER, 0x32)); /* last of the 31 names */
    CHECK(gameTextSecondLine("image", 1, room, MEMBERS, NULL, &line));
    CHECK(line.count == 6);
    CHECK(glyph(line.items, DISC, LEAD) && glyph(line.items + 1, DISC, 0x31)); /* invalid second letter */
    CHECK(glyph(line.items + 5, DISC, 0x31)); /* missing pair */
    CHECK(gameTextSecondLine("image", 1, room, BUTTONS, NULL, &line));
    CHECK(line.count == 2 && glyph(line.items, IMAGE, 0x22) && glyph(line.items + 1, IMAGE, 0x12));
    CHECK(gameTextSecondLine("disc", 1, room, BOX, NULL, &line));
    CHECK(line.count == 1 && line.items->width == 3 && line.items->character == 0x25A1);
    CHECK(!memcmp(line.items->rows, crossedBoxGlyph, sizeof line.items->rows));
    CHECK(gameTextSecondLine("disc", 1, room, EMPTY, NULL, &line) && line.count == 0);
    return 0;
}

static int numbers(const char* source, int room, int index) {
    const SecondValues v = {{0, 42, INT32_MIN, -1}, 0};
    SecondLine line;
    CHECK(gameTextSecondLine(source, 1, room, index, &v, &line));
    /* 0, 42, +42, -2147483648, the unsigned word for -1. */
    const uint8_t codes[] = {0x10, 0x24, 0x22, 0x2B, 0x24, 0x22,
                             0x2A, 0x22, 0x21, 0x24, 0x27, 0x24, 0x28, 0x23, 0x26, 0x24, 0x28,
                             0x14, 0x12, 0x19, 0x14, 0x19, 0x16, 0x17, 0x12, 0x19, 0x15};
    CHECK(line.count == (int)sizeof codes);
    for (int i = 0; i < line.count; i++) CHECK(glyph(line.items + i, DISC, codes[i]));
    return 0;
}

static int refused(void) {
    SecondValues v = {.m80_stringRef = 0x500};
    SecondLine line;
    int room = EXAMPLES - ROOM;
    CHECK(!gameTextSecondLine("other", 1, room, REFERENCE, &v, &line) && line.reason == SECOND_BAD_CODE);
    CHECK(!gameTextSecondLine("image", 1, room, NUMBERS, NULL, &line) && line.reason == SECOND_BAD_CODE);
    CHECK(!gameTextSecondLine("disc", 1, BAD_OFFSETS - ROOM, 0, NULL, &line) && line.reason == SECOND_NO_LINE);
    CHECK(!gameTextSecondLine("image", 1, BAD_OFFSETS - ROOM, 0, NULL, &line) && line.reason == SECOND_NO_LINE);
    for (int i = BAD_ESCAPE; i < ENTRIES; i++) {
        CHECK(!gameTextSecondLine("image", 1, room, i, &v, &line));
        CHECK(line.reason == (i >= BAD_GLYPH ? SECOND_BAD_LETTER : SECOND_BAD_CODE));
        CHECK(!line.items && !line.count);
    }
    return 0;
}

static int packFile(const char* id, const char* name, const void* data, size_t size) {
    char path[4096];
    snprintf(path, sizeof path, "%s/%s", gtPackDir(), id);
    if (!SDL_CreateDirectory(path)) return 0;
    snprintf(path, sizeof path, "%s/%s/%s", gtPackDir(), id, name);
    return SDL_SaveFile(path, data, size);
}

static int packText(const char* id, const char* name, const char* text) {
    return packFile(id, name, text, strlen(text));
}

/* Only the other release has this letter in the first GLYPHS entries. */
#ifdef VERSION_JP
#define FOREIGN "B"
#define NARROW "ア"
#else
#define FOREIGN "ア"
#define NARROW "ぁ"
#endif

static int makePacks(void) {
    uint8_t own[sizeof gameFont];
    memcpy(own, gameFont, 14);
    for (int g = 0; g < GLYPHS; g++)
        for (int row = 0; row < 11; row++)
            put16(own + 14 + 22 * g + row * 2, rowBits(OWN, 0x10 + g, row));
    CHECK(packFile("ink", "font.bin", own, sizeof own));
    CHECK(packText("ink", "font.map", "0 A\n1 U+00E9\n2 <\n3 >\n4 @\n"));
    CHECK(packText("ink", "pack.ini", "release=" OTHER_REGION "\nfont=pack\n"));
    CHECK(packText("ink", "field.txt",
                   "@@ field/1/0/0\nAéC" FOREIGN "<lt><gt><at><g:8>\n<wait>\n<wait><box><close>C\n"
                   "@@ field/1/0/1\n<str 0 0><weapon 0><b24 0><b25 0><ref><button 0><button 1><str 4 0>\n"
                   "@@ field/1/0/2\n<name 128><name 129><name 130><name 30>\n"
                   "@@ field/1/0/3\n<num 0><num1 1><snum 1><snum 2><num 3>\n"
                   "@@ field/1/0/4\n<delay 0><speed 255><slow 0><x6d 17><x6d 1><x6d 2>\n<x6d 184>\n<x6d 0>C\n"
                   "@@ field/1/0/5\nA<auto 0>C\n"
                   "@@ field/1/0/6\nA<str 1 0>C\n"
                   "@@ field/1/0/7\n<x6d 15>\nC<g:1><x6d 15><wait>\nC\n"
                   "@@ field/1/0/8\nAЖ\n"
                   "@@ field/1/0/9\n<str 2 0>C\n"
                   "@@ field/1/1/0\nC\n"
                   "@@ field/2/0/0\n<weapon 0><b24 0>\n"));
    CHECK(packText("ink", "kernel.txt",
                   "@@ kernel/1/1/0\nA<weapon 0>\n"
                   "@@ kernel/1/2/0\n<closeafter 1>C\n"
                   "@@ kernel/1/3/0\n<x6d 0>A\n"
                   "@@ kernel/1/23/0\n<g:1>\n"
                   "@@ kernel/1/24/0\n<g:8>\n"
                   "@@ kernel/1/25/0\né\n"
                   "@@ kernel/2/25/0\n<lt>\n"
                   "@@ kernel/1/27/0\n<at>\n"
                   "@@ kernel/1/50/1\n<gt>\n"));
    CHECK(packText("test", "pack.ini", "release=" THIS_REGION "\nfont=" THIS_REGION "\n"));
    CHECK(packText("test", "field.txt", "@@ field/1/0/0\n<g:1><name 0>\n@@ field/1/1/0\n<g:2>\n"
                                       "@@ field/1/0/1\n<g:130><g:131><g:166><g:167>" NARROW "\n"));
    CHECK(packText("away", "pack.ini", "release=" OTHER_REGION "\nfont=" OTHER_REGION "\n"));
    CHECK(packText("away", "field.txt", "@@ field/1/0/0\n<g:1>\n@@ field/1/0/1\n<name 0>\n"
                                       "@@ field/1/0/2\n" FOREIGN "\n"));
    return 0;
}

static int packReadings(void) {
    SecondLine line;
    CHECK(makePacks() == 0);
    /* readings() tried this id before it existed. Only a change of id retries it. */
    CHECK(!gameTextSecondLine("pack:test", 1, 0, 0, NULL, &line) && line.reason == SECOND_NO_SOURCE);
    CHECK(cfg.source[GT_DIALOGUE] == GT_SOURCE_OTHER);
    CHECK(gameTextSecondLine("pack:ink", 1, 0, 0, NULL, &line));
    CHECK(line.reason == SECOND_OK && line.count == 13);
    CHECK(picture(line.items, OWN, 0x10, 'A')); /* even though both releases have it */
    CHECK(picture(line.items + 1, OWN, 0x11, 0xE9));
    CHECK(glyph(line.items + 2, DISC, 0x10 + gtUnicodeGlyph(THIS_REGION, 'C', NULL)));
    const char* foreign = FOREIGN;
    CHECK(glyph(line.items + 3, OTHER, 0x10 + gtUnicodeGlyph(OTHER_REGION, gtNextUtf8(&foreign), NULL)));
    CHECK(picture(line.items + 4, OWN, 0x12, '<'));
    CHECK(picture(line.items + 5, OWN, 0x13, '>'));
    CHECK(picture(line.items + 6, OWN, 0x14, '@'));
    CHECK(picture(line.items + 7, OWN, 0x18, 0));
    CHECK(line.items[8].kind == SECOND_NEWLINE && line.items[9].kind == SECOND_WAIT);
    CHECK(line.items[10].kind == SECOND_WAIT && line.items[11].character == 0x25A1);
    CHECK(line.items[11].width == 3 && !memcmp(line.items[11].rows, crossedBoxGlyph, sizeof line.items[11].rows));
    CHECK(line.items[12].kind == SECOND_CLOSE);
    CHECK(!gameTextSecondLine("pack:ink", 1, 0, 10, NULL, &line) && line.reason == SECOND_NO_LINE);
    CHECK(!gameTextSecondLine("pack:ink", 1, 1, 0, NULL, &line) && line.reason == SECOND_SCRIPTS_DIFFER);

    /* Replacing the file doesn't affect the kept pack. */
    CHECK(packText("ink", "field.txt", "@@ field/1/0/0\né\n"));
    SecondValues v = {0};
    CHECK(gameTextSecondLine("pack:ink", 1, 0, 1, &v, &line) && line.count == 10);
    CHECK(picture(line.items, OWN, 0x10, 'A'));
    CHECK(picture(line.items + 1, OWN, 0x18, 0)); /* weapon inside pack text */
    CHECK(picture(line.items + 2, OWN, 0x18, 0));
    CHECK(picture(line.items + 3, OWN, 0x11, 0xE9));
    CHECK(glyph(line.items + 4, DISC, 0x29)); /* missing bank 25 uses the running disc */
    CHECK(picture(line.items + 5, OWN, 0x11, 0xE9)); /* ref */
    CHECK(picture(line.items + 6, OWN, 0x13, '>')); /* button */
    CHECK(glyph(line.items + 7, DISC, 0x11) && glyph(line.items + 9, DISC, 0x13));
    CHECK(picture(line.items + 8, OWN, 0x18, 0)); /* weapon inside running bank 4 */

    CHECK(gameTextSecondLine("pack:ink", 1, 0, 2, NULL, &line) && line.count == 6);
    CHECK(glyph(line.items, OTHER, LEAD) && glyph(line.items + 1, OTHER, 0x32));
    CHECK(glyph(line.items + 2, DISC, LEAD) && glyph(line.items + 3, DISC, 0x35));
    CHECK(picture(line.items + 4, OWN, 0x14, '@'));
    CHECK(glyph(line.items + 5, OTHER, 0x32));
    CHECK(numbers("pack:ink", 0, 3) == 0);
    CHECK(gameTextSecondLine("pack:ink", 1, 0, 4, NULL, &line) && line.count == 4);
    CHECK(glyph(line.items, DISC, 0x11) && line.items[1].kind == SECOND_NEWLINE);
    CHECK(line.items[2].kind == SECOND_WAIT && glyph(line.items + 3, DISC, LEAD + 1));
    for (int i = 5; i <= 6; i++) {
        CHECK(gameTextSecondLine("pack:ink", 1, 0, i, NULL, &line) && line.count == 2);
        CHECK(picture(line.items, OWN, 0x10, 'A') && line.items[1].kind == SECOND_CLOSE);
    }
    /* 0B's 0F starts an escape. The next bytes make 01 (speed, with
     * C's code as its operand), then later 02 01 (auto-close). */
    CHECK(gameTextSecondLine("pack:ink", 1, 0, 7, NULL, &line) && line.count == 2);
    CHECK(picture(line.items, OWN, 0x11, 0xE9) && line.items[1].kind == SECOND_CLOSE);
    CHECK(!gameTextSecondLine("pack:ink", 1, 0, 8, NULL, &line) && line.reason == SECOND_BAD_LETTER);
    CHECK(!line.items && !line.count);
    CHECK(gameTextSecondLine("pack:ink", 1, 0, 9, NULL, &line) && line.count == 1);
    CHECK(glyph(line.items, DISC, 0x10 + gtUnicodeGlyph(THIS_REGION, 'C', NULL))); /* 0 ended just the substring */
    GtImage second = images[DISC];
    second.info.disc = 2;
    retail.image[1] = &second;
    other.tried[1] = 1;
    CHECK(gameTextSecondLine("pack:ink", 2, 0, 0, NULL, &line) && line.count == 2);
    CHECK(picture(line.items, OWN, 0x18, 0)); /* disc 1's weapon */
    CHECK(picture(line.items + 1, OWN, 0x12, '<')); /* disc 2's bank 24 */
    CHECK(!gameTextSecondLine("pack:ink", 2, 0, 1, NULL, &line) && line.reason == SECOND_NO_LINE);
    retail.image[1] = NULL;

    CHECK(gameTextSecondLine("pack:test", 1, 0, 0, NULL, &line) && line.count == 3);
    CHECK(glyph(line.items, DISC, 0x11));
    CHECK(glyph(line.items + 1, DISC, LEAD) && glyph(line.items + 2, DISC, 0x31));
    CHECK(gameTextSecondLine("pack:test", 1, 1, 0, NULL, &line) && glyph(line.items, DISC, 0x12));
    CHECK(gameTextSecondLine("pack:ink", 1, 0, 0, NULL, &line) && line.count == 1);
    CHECK(picture(line.items, OWN, 0x11, 0xE9)); /* the replacement file */
    CHECK(gameTextSecondLine("pack:away", 1, 0, 0, NULL, &line) && line.count == 1);
    CHECK(glyph(line.items, OTHER, 0x11));
    return 0;
}

static int sharedEnds(void) {
    SecondLine line;
    /* Ordinary tables reject decreasing offsets. Even in order, the
     * second entry's end code cannot finish the first. */
    CHECK(!gameTextSecondLine("disc", 1, SHARED - ROOM, 1, NULL, &line) && line.reason == SECOND_NO_LINE);
    CHECK(!gameTextSecondLine("disc", 1, EXAMPLES - ROOM, BANK_WHOLE, NULL, &line) && line.reason == SECOND_BAD_CODE);
    CHECK(!gameTextSecondLine("disc", 1, ORDERED - ROOM, 0, NULL, &line) && line.reason == SECOND_BAD_CODE);
    CHECK(gameTextSecondLine("disc", 1, ORDERED - ROOM, 1, NULL, &line));
    CHECK(line.count == 1 && glyph(line.items, DISC, 0x13));

    /* Use the font already loaded for the image. Only its table rule changes. */
    int saved = images[IMAGE].info.j2cChinese;
    images[IMAGE].info.j2cChinese = 1;
    for (int bank = 0; bank <= 1; bank++) {
        int room = bank ? EXAMPLES - ROOM : SHARED - ROOM;
        int first = bank ? BANK_TAIL : 0;
        CHECK(gameTextSecondLine("image", 1, room, first + 1, NULL, &line));
        CHECK(line.count == 2 && glyph(line.items, IMAGE, 0x11) && glyph(line.items + 1, IMAGE, 0x13));
        CHECK(gameTextSecondLine("image", 1, room, first, NULL, &line));
        CHECK(line.count == 1 && glyph(line.items, IMAGE, 0x13));
        CHECK(!gameTextSecondLine("image", 1, room, first + 2, NULL, &line));
        CHECK(line.reason == SECOND_BAD_CODE && !line.items && !line.count);
    }
    images[IMAGE].info.j2cChinese = saved;
    return 0;
}

static int narrowLetters(void) {
    CdImageInfo saved = images[DISC].info;
    images[DISC].info.megeraRussian = 1;
    images[DISC].info.mod = "translation";
    images[DISC].info.language = "ru";
    const GtFont* game = runningFont();
    uint8_t before[sizeof *game];
    memcpy(before, game, sizeof before);
    const int codes[] = {0x92, 0x93, 0xB6, 0xB7}, widths[] = {3, 2, 2, 3};
    const SecondValues zero = {0};
    SecondLine line;
    for (int i = 0; i < 2; i++) {
        CHECK(gameTextSecondLine(i ? "other" : "disc", 1, EXAMPLES - ROOM, WIDTHS, &zero, &line));
        CHECK(line.count == 9);
        for (int k = 0; k < 4; k++) {
            if (i) CHECK(glyph(line.items + k, OTHER, codes[k]));
            else CHECK(pictureWidth(line.items + k, DISC, codes[k], 0, widths[k]));
            CHECK(pictureWidth(line.items + 4 + k, DISC, codes[k], 0, widths[k])); /* renamed */
        }
        CHECK(pictureWidth(line.items + 8, DISC, 0x93, 0, 2)); /* number */
    }
    CHECK(gameTextSecondLine("pack:test", 1, 0, 1, NULL, &line) && line.count == 5);
    for (int k = 0; k < 4; k++) CHECK(pictureWidth(line.items + k, DISC, codes[k], 0, widths[k]));
    /* A literal supplies its own character. Keep the game's choice of glyph. */
    const char* text = NARROW;
    unsigned cp = gtNextUtf8(&text);
    int code = 0x10 + gtUnicodeGlyph(THIS_REGION, cp, NULL);
    CHECK(code >= 0x93 && code <= 0xB6 && pictureWidth(line.items + 4, DISC, code, cp, 2));
    CHECK(runningFont() == game && !memcmp(before, game, sizeof before));
    for (int k = 0; k < 4; k++) CHECK(gtFontWide(game, codes[k] - 0x10));
    images[DISC].info = saved;
    return 0;
}

static int translations(void) {
    CdImageInfo disc = images[DISC].info, away = images[OTHER].info, image = images[IMAGE].info;
    SecondLine line;
    images[DISC].info.mod = "edition";
    CHECK(gameTextSecondLine("disc", 1, 0, 0, NULL, &line) && glyph(line.items, DISC, 0x11));
    int us = !strcmp(THIS_REGION, "US") ? DISC : OTHER;
    images[us].info.mod = "edition";
    images[us].info.language = "en";
    CHECK(gameTextSecondLine(us == DISC ? "disc" : "other", 1, 0, 0, NULL, &line));
    CHECK(glyph(line.items, us, 0x11 + us));
    images[OTHER].info = away;

    /* The running disc cannot identify even an identical picture in a
     * text image. A verified, unpatched image can do the reverse. */
    images[DISC].info.language = "fr";
    CHECK(gameTextSecondLine("disc", 1, 0, 0, NULL, &line) && line.count == 6);
    CHECK(picture(line.items, DISC, 0x11, 0) && picture(line.items + 4, DISC, 0x12, 0));
    CHECK(gameTextSecondLine("image", 1, 0, 0, NULL, &line) && line.count == 6);
    CHECK(picture(line.items + 4, IMAGE, 0x12, 0));
    CHECK(gameTextSecondLine("pack:test", 1, 0, 0, NULL, &line) && line.count == 3);
    CHECK(picture(line.items, DISC, 0x11, 0) && picture(line.items + 2, DISC, 0x31, 0));
    images[IMAGE].info.release = 1;
    CHECK(gameTextSecondLine("disc", 1, 0, 0, NULL, &line) && line.count == 6);
    CHECK(picture(line.items, DISC, 0x11, 0) && glyph(line.items + 4, DISC, 0x12));
    images[DISC].info = disc;
    images[IMAGE].info = image;

    images[OTHER].info.mod = "translation";
    images[OTHER].info.language = "de";
    strcpy(images[IMAGE].info.region, OTHER_REGION);
    CHECK(gameTextSecondLine("other", 1, 0, 0, NULL, &line) && line.count == 6);
    CHECK(picture(line.items, OTHER, 0x12, 0));
    CHECK(gameTextSecondLine("pack:away", 1, 0, 0, NULL, &line) && picture(line.items, OTHER, 0x11, 0));
    CHECK(gameTextSecondLine("pack:away", 1, 0, 1, NULL, &line) && line.count == 2);
    CHECK(picture(line.items + 1, OTHER, 0x32, 0));
    CHECK(gameTextSecondLine("image", 1, EXAMPLES - ROOM, BANKS, NULL, &line) && line.count == 7);
    CHECK(picture(line.items + 6, IMAGE, 0x14, 0));
    images[IMAGE].info.release = 1;
    CHECK(gameTextSecondLine("other", 1, EXAMPLES - ROOM, BANKS, NULL, &line) && line.count == 7);
    CHECK(picture(line.items, OTHER, 0x11, 0) && glyph(line.items + 6, OTHER, 0x14));
    images[OTHER].info = away;
    images[IMAGE].info = image;
    return 0;
}

static int absentDisc(void) {
    SecondLine line;
    /* Compare a text image of the other region with that region's font,
     * then remove the comparison font. The picture itself never changes. */
    strcpy(images[IMAGE].info.region, OTHER_REGION);
    CHECK(gameTextSecondLine("image", 1, EXAMPLES - ROOM, BANKS, NULL, &line) && line.count == 7);
    CHECK(glyph(line.items + 6, OTHER, 0x14));
    forgetSource(SRC_OTHER);
    other.image[0] = NULL;
    CHECK(gameTextSecondLine("image", 1, EXAMPLES - ROOM, BANKS, NULL, &line) && line.count == 7);
    CHECK(picture(line.items + 6, IMAGE, 0x14, 0));
    strcpy(images[IMAGE].info.region, THIS_REGION);

    CHECK(gameTextSecondLine("pack:away", 1, 0, 1, NULL, &line) && line.count == 2);
    CHECK(glyph(line.items, DISC, LEAD) && glyph(line.items + 1, DISC, 0x31));
    CHECK(!gameTextSecondLine("pack:away", 1, 0, 0, NULL, &line) && line.reason == SECOND_BAD_LETTER);
    CHECK(!gameTextSecondLine("pack:away", 1, 0, 2, NULL, &line) && line.reason == SECOND_BAD_LETTER);
    return 0;
}

static int packLimits(void) {
    static const struct {
        const char* text;
        SecondReason reason;
    } bad[] = {
        {"C<unknown>", SECOND_BAD_CODE}, {"<ref 1>", SECOND_BAD_CODE}, {"<name>", SECOND_BAD_CODE},
        {"<str 0>", SECOND_BAD_CODE}, {"<str 256 0>", SECOND_BAD_CODE}, {"<str 0 -1>", SECOND_BAD_CODE},
        {"<delay 256>", SECOND_BAD_CODE}, {"<speed 4294967297>", SECOND_BAD_CODE},
        {"<slow 1a>", SECOND_BAD_CODE}, {"<close", SECOND_BAD_CODE}, {"<x6d 15>", SECOND_BAD_CODE},
        {"<x6d 4>", SECOND_BAD_CODE}, {"<str 0 9>", SECOND_BAD_CODE}, /* endless */
        {"<str 0 0>", SECOND_BAD_CODE}, /* nine levels */
        {"<g:170>", SECOND_BAD_LETTER}, {"C\xE3\x81", SECOND_BAD_LETTER},
        {"\xC1\x81", SECOND_BAD_LETTER}, {"\xED\xA0\x80", SECOND_BAD_LETTER}, {"Ж", SECOND_BAD_LETTER}
    };
    CHECK(packText("limits", "pack.ini", "release=" THIS_REGION "\n"));
    CHECK(packText("limits", "kernel.txt",
                   "@@ kernel/1/1/0\n<str 0 1>\n@@ kernel/1/1/1\n<str 0 2>\n"
                   "@@ kernel/1/1/2\n<str 0 3>\n@@ kernel/1/1/3\n<str 0 4>\n"
                   "@@ kernel/1/1/4\n<str 0 5>\n@@ kernel/1/1/5\n<str 0 6>\n"
                   "@@ kernel/1/1/6\n<str 0 7>\n@@ kernel/1/1/7\n<str 0 8>\n"
                   "@@ kernel/1/1/8\n<g:0>\n@@ kernel/1/1/9\n<str 0 9>\n"));
    char path[4096];
    snprintf(path, sizeof path, "%s/limits/field.txt", gtPackDir());
    FILE* f = fopen(path, "wb");
    CHECK(f != NULL);
    int cases = (int)(sizeof bad / sizeof bad[0]);
    for (int i = 0; i < cases; i++) fprintf(f, "@@ field/1/0/%d\n%s\n", i, bad[i].text);
    /* Both sides of the item and step limits, counting the end code. */
    for (int i = 0; i < 2; i++) {
        fprintf(f, "@@ field/1/2/%d\n", i);
        for (int j = 0; j < 4096 + i; j++) fputc('C', f);
        fprintf(f, "\n@@ field/1/2/%d\n", i + 2);
        for (int j = 0; j < 8191 + i; j++) fputs("<delay 0>", f);
        fputc('\n', f);
    }
    fputs("@@ field/1/2/4\n<str 0 1>\n", f); /* eight levels */
    CHECK(!ferror(f) && fclose(f) == 0);
    SecondLine line;
    for (int i = 0; i < cases; i++) {
        CHECK(!gameTextSecondLine("pack:limits", 1, 0, i, NULL, &line));
        CHECK(line.reason == bad[i].reason && !line.items && !line.count);
    }
    CHECK(gameTextSecondLine("pack:limits", 1, 2, 0, NULL, &line) && line.count == 4096);
    CHECK(!gameTextSecondLine("pack:limits", 1, 2, 1, NULL, &line) && line.reason == SECOND_BAD_CODE);
    CHECK(gameTextSecondLine("pack:limits", 1, 2, 2, NULL, &line) && line.count == 0);
    CHECK(!gameTextSecondLine("pack:limits", 1, 2, 3, NULL, &line) && line.reason == SECOND_BAD_CODE);
    CHECK(gameTextSecondLine("pack:limits", 1, 2, 4, NULL, &line) && line.count == 1);
    CHECK(glyph(line.items, DISC, 0x10)); /* empty font= */
    CHECK(!gameTextSecondLine("pack:missing", 1, 0, 0, NULL, &line) && line.reason == SECOND_NO_SOURCE);
    return 0;
}

/* Compare what both text modules actually send to a save state, including
 * any glyph snapshots. Start with a nonempty text already in the game. */
struct XgState {
    size_t used, glyphBytes;
    uint8_t bytes[8192];
};
int xgStateLoading(const XgState* s) { (void)s; return 0; }
void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    if (!strcmp(tag, "glyphs")) s->glyphBytes = n;
    if (n > sizeof s->bytes - s->used) abort();
    memcpy(s->bytes + s->used, p, n);
    s->used += n;
}
size_t xgStateLen(XgState* s, const char* tag, size_t n) {
    xgStateIo(s, tag, &n, sizeof n);
    return n;
}
static void save(XgState* s) {
    gametextStateIo(s);
    gametextFontStateIo(s);
}

int main(int argc, char** argv) {
    CHECK(argc == 2 && SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_PACK_DIR", argv[1], true));
    for (int i = 0; i < IMAGES; i++) makeImage(i);
    retail.image[0] = &images[DISC];
    sources[SRC_OTHER].image[0] = &images[OTHER];
    sources[SRC_IMAGE].image[0] = &images[IMAGE];
    retail.tried[0] = sources[SRC_OTHER].tried[0] = sources[SRC_IMAGE].tried[0] = 1;
    cfg.source[GT_DIALOGUE] = GT_SOURCE_OTHER;
    SourceTable* current = fieldSource(fieldText(1, 0), SRC_OTHER);
    CHECK(current && sourceText(current, 0, GT_DIALOGUE) != NULL);
    uint32_t used = arenaUsed, count = arenaCount;
    CHECK(used > 0 && count > 0);
    gameState.m1D34_currentParty[1] = 1;
    gameState.m1D34_currentParty[2] = 0xFF;
    const uint8_t defaults[] = {LEAD, 0, 0x31, 0, 0xAA}; /* ignore bytes past the end */
    memcpy(gameState.m0_names[0], defaults, sizeof defaults);
    memcpy(gameState.m0_names[1], defaults, sizeof defaults);
    gameState.m0_names[1][2] = 0x35;
    const uint8_t renamed[] = {0x92, 0x93, 0xB6, 0xB7, 0};
    memcpy(gameState.m0_names[2], renamed, sizeof renamed);
    gameState.m0_names[30][0] = 0x31;
    dpadButtonMapping[0] = 5; /* becomes slot 1, the next button has none */
    crossedBoxGlyph[10] = 0x123;

    XgState before = {0}, after = {0};
    uint8_t original[sizeof gameState], buttons[sizeof dpadButtonMapping], font[sizeof gameFont];
    uint8_t box[sizeof crossedBoxGlyph];
    memcpy(box, crossedBoxGlyph, sizeof box);
    memcpy(original, &gameState, sizeof original);
    memcpy(buttons, dpadButtonMapping, sizeof buttons);
    memcpy(font, gameFont, sizeof font);
    save(&before);
    CHECK(readings() == 0);
    CHECK(parts() == 0);
    CHECK(numbers("image", EXAMPLES - ROOM, NUMBERS) == 0);
    CHECK(refused() == 0);
    CHECK(packReadings() == 0);
    CHECK(sharedEnds() == 0);
    CHECK(narrowLetters() == 0);
    CHECK(translations() == 0);
    CHECK(absentDisc() == 0);
    CHECK(packLimits() == 0);
    save(&after);
    CHECK(arenaUsed == used && arenaCount == count);
    CHECK(before.glyphBytes > 0 && before.glyphBytes == after.glyphBytes);
    CHECK(before.used > 0 && before.used == after.used && !memcmp(before.bytes, after.bytes, before.used));
    CHECK(!memcmp(original, &gameState, sizeof original));
    CHECK(!memcmp(buttons, dpadButtonMapping, sizeof buttons));
    CHECK(!memcmp(font, gameFont, sizeof font));
    CHECK(!memcmp(box, crossedBoxGlyph, sizeof box));
    CHECK(cfg.source[GT_DIALOGUE] == GT_SOURCE_OTHER && cfg.given[GT_DIALOGUE] == 1 && !cfg.kept[GT_DIALOGUE]);
    forgetSource(SRC_OTHER);
    forgetSource(SRC_IMAGE);
    free(fields);
    free(fonts.runningData);
    printf("gametext_secondtest: %d checks passed\n", checks);
    return 0;
}
