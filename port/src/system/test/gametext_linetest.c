/* The line a window shows (gametext.h gameTextLineAt, gameTextWaits): its
 * number from the place its text begins at, and how far the printer is. */
#include "../gametext.c"

static int checks, failures;
#include "test/check.h"

static const u8 *heapStart, *heapEnd; /* a block of the game's heap */
u8* pcHeapBlockEnd(const void* p) {
    return heapStart != NULL && (const u8*)p >= heapStart && (const u8*)p < heapEnd ? (u8*)heapEnd : NULL;
}
u8 *rawFieldDialogBundle, *battleEventVarDialogueBundle, *worldmapFile1Buffer_1C;
s32 fieldMapNumber;
s32 worldmapFile1;
int pcWideGetMode(void) { return PC_WIDE_FIELD; }
static uint8_t font[14 + 22 * 0xC0];

/* The font is the test's (main): no disc is asked. */
u8* getFontData(void) { return font; }
int cdBootDiscNumber(void) { return 1; }
const char* cdSwapPath(int which) { (void)which; return NULL; }
GtImage* gtImageOpen(const char* path, char* why, size_t size) { (void)path; (void)why; (void)size; return NULL; }
void gtImageClose(GtImage* image) { (void)image; }
int gtImageDisc(const GtImage* image) { (void)image; return 0; }
uint8_t* gtImageFont(GtImage* image, int* size) { (void)image; (void)size; return NULL; }

/* The known tables name a battle's lines and the places: gametext_secondtest.c. */
int gtImageTables(GtImage* image, GtVisit visit, void* user) { (void)image; (void)visit; (void)user; return 0; }
int gtImageJ2cChinese(const GtImage* image) { (void)image; return 0; }
int gtTableParse(const uint8_t* base, int size, GtTable* out) { (void)base; (void)size; (void)out; return 0; }
uint64_t gtFingerprint(const uint8_t* base, int size) { (void)base; (void)size; return 0; }
int gtKeyCategory(const GtKey* key) { (void)key; return -1; }
u32* getTextBundle(void) { return NULL; }

static void put16(uint8_t* p, int value) {
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

/* Six lines from +16 on, after them the sizes: 1 and 4 share a place, 5 goes back. */
static uint8_t room[80];
static const int offsets[6] = {28, 32, 40, 44, 32, 30};

static void lines(void) {
    int table = -1;
    put16(room, 5);
    for (int i = 0; i < 6; i++) put16(room + 4 + 2 * i, offsets[i]);
    put16(room + 16, 50); /* the first line's size: no offset */
    EXPECT(gameTextLineAt(room + 28, &table) == -1); /* no room yet */
    rawFieldDialogBundle = room;
    fieldMapNumber = 12;
    EXPECT(gameTextLineAt(room + 28, &table) == 0 && table == SECOND_ROOM);
    EXPECT(gameTextLineAt(room + 40, &table) == 2 && gameTextLineAt(room + 44, &table) == 3);
    EXPECT(gameTextLineAt(room + 30, &table) == 5);
    EXPECT(gameTextLineAt(room + 32, &table) == -1); /* two lines there */
    EXPECT(gameTextLineAt(room + 29, &table) == -1 && gameTextLineAt(room + 50, &table) == -1);
    EXPECT(gameTextLineAt(NULL, &table) == -1);
    static const u8 prompt[] = {0x20, 0};
    EXPECT(gameTextLineAt(prompt, &table) == -1);

    /* a text from another source */
    static const u8 given[70][2];
    noteLine(room, 3, given[0], GT_SCOPE_FIELD);
    noteLine(room, 1, given[1], GT_SCOPE_FIELD);
    EXPECT(gameTextLineAt(given[0], &table) == 3 && gameTextLineAt(given[1], &table) == 1);
    noteLine(room, 4, given[1], GT_SCOPE_FIELD); /* two lines with the same text: the last one asked for */
    EXPECT(gameTextLineAt(given[1], &table) == 4);
    noteLine(prompt, 2, given[2], GT_SCOPE_FIELD); /* another table's */
    noteLine(room, 2, NULL, GT_SCOPE_FIELD);       /* the table's own was used */
    EXPECT(gameTextLineAt(given[2], &table) == -1);
    fieldMapNumber = 13;
    EXPECT(gameTextLineAt(given[0], &table) == -1);
    noteLine(room, 5, given[0], GT_SCOPE_FIELD);
    EXPECT(gameTextLineAt(given[0], &table) == 5);
    fieldMapNumber = 12 | 0x4000; /* the room again, by its other number */
    EXPECT(gameTextLineAt(given[0], &table) == 3);
    for (int i = 6; i < 70; i++) noteLine(room, i, given[i], GT_SCOPE_FIELD);
    EXPECT(gameTextLineAt(given[0], &table) == -1 && gameTextLineAt(given[6], &table) == 6 &&
           gameTextLineAt(given[69], &table) == 69); /* the last 64 */
}

/* Nothing is read past the block a table or a text is in, whatever they say. */
static void ends(void) {
    int table, before;
    u8* block = malloc(12);
    EXPECT(block != NULL);
    memset(block, 0xFF, 12); /* a table of 65536 lines */
    heapStart = block;
    heapEnd = block + 12;
    rawFieldDialogBundle = block;
    EXPECT(gameTextLineAt(block + 8, &table) == -1 && gameTextLineAt(block + 12, &table) == -1);
    static const u8 cut[][2] = {{0x20, 0xB8}, {0x20, 15}, {0x20, 2}, {0x20, 3}, {0x20, 0xFF}, {0x20, 0x21}};
    for (int i = 0; i < 6; i++) {
        memcpy(block + 10, cut[i], 2);
        EXPECT(gameTextWaits(block + 10, block + 11, 0, &before) == (i == 2 || i == 3) && before == 0);
    }
    heapStart = heapEnd = NULL;
    rawFieldDialogBundle = NULL;
    free(block);
}

static void waits(void) {
    /* a letter, a wait and its new line, two letters of two bytes with a 2 as their second, a name, a wait, a close */
    static const u8 s[] = {0x20, 2, 1, 0xB8, 2, 0xB8, 3, 15, 5, 2, 0x21, 2, 0x22, 15, 2, 9, 0x23, 2, 0};
    int before = -1;
    EXPECT(gameTextWaits(s, s, 0, &before) == 3 && before == 0); /* to the first close */
    EXPECT(gameTextWaits(s, s + 1, 0, &before) == 3 && before == 0);
    EXPECT(gameTextWaits(s, s + 3, 1, &before) == 3 && before == 0); /* it waits there */
    EXPECT(gameTextWaits(s, s + 3, 0, &before) == 3 && before == 1);
    EXPECT(gameTextWaits(s, s + 9, 1, &before) == 3 && before == 1); /* inside the name's code */
    EXPECT(gameTextWaits(s, s + 12, 1, &before) == 3 && before == 1);
    EXPECT(gameTextWaits(s, s + 12, 0, &before) == 3 && before == 2);
    EXPECT(gameTextWaits(s, s + 16, 1, &before) == 3 && before == 2); /* it closes by itself */
    static const u8 close[] = {0x20, 3, 0x21, 2, 0};
    EXPECT(gameTextWaits(close, close + 2, 0, &before) == 1 && before == 1);
    static const u8 brought[] = {0xFF, 0xFF, 0xFF, 0xC2, 2, 2, 0x20, 0}; /* the crossed box, another source's letter */
    EXPECT(gameTextWaits(brought, brought + 6, 0, &before) == 1 && before == 1);
    static const u8 broken[] = {0x20, 15, 0x7F, 2, 2, 0}; /* the printer never gets past this code */
    EXPECT(gameTextWaits(broken, broken + 5, 0, &before) == 0 && before == 0);
    static const u8 none[] = {0};
    EXPECT(gameTextWaits(none, none, 1, &before) == 0 && before == 0);
}

static void under(void) {
    /* a page, a wait; a question, two answers of a letter, a blank line, two lines more, the last a name */
    static const u8 s[] = {0x20, 1, 0x20, 2, 1, 0x20, 1, 0x21, 1, 0x22, 1, 1, 0x20, 0x20, 1, 15, 5, 2, 0};
    EXPECT(gameTextLinesUnder(s, 8, 2) == 2 && gameTextLinesUnder(s, 8, 4) == 1 && gameTextLinesUnder(s, 8, 0) == 4);
    EXPECT(gameTextLinesUnder(s, 8, 5) == 0 && gameTextLinesUnder(s, 8, 9) == 0);
    EXPECT(gameTextLinesUnder(s, 4, 0) == 2); /* the window has gone on to the last four */
    static const u8 plain[] = {0x20, 1, 0x21, 1, 0x22, 0};
    EXPECT(gameTextLinesUnder(plain, 4, 2) == 0 && gameTextLinesUnder(plain, 2, 1) == 0);
    static const u8 broken[] = {0x20, 15, 0x7F, 1, 0x20, 0};
    EXPECT(gameTextLinesUnder(broken, 4, 0) == 0);
}

int main(void) {
    put16(font + 2, 14);
    put16(font + 4, 0xB8); /* two-byte codes from here */
    put16(font + 6, (0xB8 - 0x10) * 22);
    put16(font + 12, 0x10);
    for (int c = 0x20; c < 0x23; c++) font[14 + 22 * (c - 0x10)] = 1; /* these letters have ink */
    fonts.runningTried = 1;
    fonts.runningData = font;
    CHECK(gtFontParse(font, sizeof font, &fonts.running));
    lines();
    under();
    ends();
    waits();
    printf("gametext_linetest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
