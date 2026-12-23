/* The button symbols a text types (game/main/dialog_buttons.c, included whole): how many bytes each code takes, which
 * symbols show the player's button and which stay as typed, what they become, and the record of each window's text.
 * The font's codes, the face-button strings and the texts are made up, no disc; the pad and the text banks are stubs. */
#include <stdio.h>
#include <string.h>

#include "../../game/main/dialog_buttons.c"

static int checks, failures;
#include "test/check.h"

/* ---- the made-up font and strings --------------------------------------------------------- */

#define LEAD 0xE0 /* the first byte of the two-byte characters: this and above */

/* A symbol's bytes in a text, and the code the printer reads there (c is 0 for a one-byte character). */
typedef struct {
    u8 bytes[2];
    s32 size;
    u16 c;
    s32 id;
} Symbol;

/* The second one's bytes are the same, so that a scan that starts inside an escape's operands loses its place. */
static const Symbol symbols[4] = {
    {{0x70}, 1, 0, 0x70},
    {{0xE6, 0xE6}, 2, 0xE6, 0xE6},
    {{0x72}, 1, 0, 0x72},
    {{0xE2, 0x73}, 2, 0xE2, 0x73},
};
static const u8 word[] = {0x91, 0xE3, 0x42, 0x93}; /* after the symbol in the face-button strings */
/* the US text's spelled word, as dialog_buttons.c has it: with a small b, with a capital one */
static const u8 spelledSmall[] = {0x3E, 0x51, 0x50, 0x50, 0x4B, 0x4A};
static const u8 spelledCapital[] = {0x21, 0x51, 0x50, 0x50, 0x4B, 0x4A};

static int firstSymbol; /* the symbol of slot 0's string; the other slots' follow */
static const Symbol* symbolOf(int slot) { return &symbols[(slot + firstSymbol) % 4]; }

/* ---- what dialog_buttons.c calls ---------------------------------------------------------- */

PcDialogButtonText pcButtonText[PC_BUTTON_TEXTS];
u32 pcButtonTextNext;

static u8 faceBank[1], otherBank[1]; /* only their addresses count */
static u8* banks[64];
static u8** textBanks;
static u8 faceStrings[4][8];
static int mapped[4];       /* the slot whose button the player presses for each */
static int picturesSwapped; /* the disc's pictures of the face buttons are swapped in pairs */
static int glyphBrought;    /* FF C0..FE xx is a glyph the text's source brought */
static unsigned char padText[4][3] = {{0xFF, 0x90}, {0xFF, 0x91}, {0xFF, 0x92}, {0xFF, 0x93}};

s32 pcDialogTwoByteLead(void) { return LEAD; }
u8** pcDialogTextBanks(void) { return textBanks; }
u8* getDialogParamPointer(u8* bank, s32 slot) {
    EXPECT(bank == faceBank);
    EXPECT(slot >= 0 && slot < 4);
    return faceStrings[slot & 3];
}
const u16* pcGameTextGlyph(const u8* s, u16* width) {
    static const u16 rows[11];
    if (!glyphBrought || s[1] < 0xC0 || s[1] == 0xFF) return NULL;
    *width = 2;
    return rows;
}
int pcPadDialogSlot(int slot) {
    EXPECT(slot >= 0 && slot < 4);
    return mapped[slot & 3];
}
unsigned char* pcPadDialogText(int slot) {
    EXPECT(slot >= 0 && slot < 4);
    return padText[slot & 3];
}
int pcPadDiscButtonPictures(void) { return picturesSwapped; }

/* ---- the texts and the calls -------------------------------------------------------------- */

static DialogWindow18 windows[PC_BUTTON_TEXTS + 1];
/* In one array: the code compares a record's text with the symbol's place. */
enum { EARLIER, TEXT, LATER, PLACES };
static u8 texts[PLACES][64];

/* No window has a record, and nothing keeps a symbol from changing: slot n's button is slot 3 - n's. */
static void reset(int first) {
    firstSymbol = first;
    for (int i = 0; i < 64; i++) banks[i] = otherBank;
    banks[0xC4 / 4] = faceBank;
    textBanks = banks;
    memset(faceStrings, 0, sizeof faceStrings);
    for (int slot = 0; slot < 4; slot++) {
        const Symbol* s = symbolOf(slot);
        memcpy(faceStrings[slot], s->bytes, (size_t)s->size);
        memcpy(faceStrings[slot] + s->size, word, sizeof word);
        mapped[slot] = 3 - slot;
    }
    picturesSwapped = glyphBrought = 0;
    memset(windows, 0, sizeof windows);
    memset(pcButtonText, 0, sizeof pcButtonText);
    pcButtonTextNext = 0;
    memset(texts, 0, sizeof texts);
}

static u8* add(u8* out, const u8* bytes, size_t n) {
    memcpy(out, bytes, n);
    return out + n;
}

/* Write the text a plan spells for slot's symbol; the place of its '@', where the printer is.
 *   S the symbol       O another slot's symbol       H a character that shares one half of the symbol's code
 *   x a letter         w the face-button strings' word       b, B the spelled word       - without its last byte
 *   n a new line       5 3 4 e the escapes 0F 05 00, 0F 03 (the symbol's code for operands), 0F 04, 0F 0B */
static const u8* put(int place, const char* plan, int slot) {
    const Symbol* s = symbolOf(slot);
    const Symbol* other = symbolOf(slot ^ 1);
    const u8 half[2] = {s->size == 1 ? 0xE2 : s->bytes[0], s->size == 1 ? s->bytes[0] : s->bytes[1] ^ 1};
    const u8 string[4] = {0xF, 3, s->bytes[0], s->bytes[s->size - 1]};
    u8* out = texts[place];
    const u8* at = NULL;

    memset(out, 0, sizeof texts[place]);
    for (; *plan != '\0'; plan++) {
        switch (*plan) {
        case '@': at = out; break;
        case 'S': out = add(out, s->bytes, (size_t)s->size); break;
        case 'O': out = add(out, other->bytes, (size_t)other->size); break;
        case 'H': out = add(out, half, 2); break;
        case 'x': *out++ = 0x61; break;
        case 'w': out = add(out, word, sizeof word); break;
        case 'b': out = add(out, spelledSmall, sizeof spelledSmall); break;
        case 'B': out = add(out, spelledCapital, sizeof spelledCapital); break;
        case '-': *--out = 0; break;
        case 'n': *out++ = 1; break;
        case '5': out = add(out, (const u8[]){0xF, 5, 0}, 3); break;
        case '3': out = add(out, string, 4); break;
        case '4': out = add(out, (const u8[]){0xF, 4}, 2); break;
        case 'e': out = add(out, (const u8[]){0xF, 0xB}, 2); break;
        default: EXPECTF(0, "no such letter in a plan: %c", *plan);
        }
    }
    return at;
}

/* The same in the place of the window's own text, which it has begun. */
static const u8* begin(const char* plan, int slot) {
    const u8* at = put(TEXT, plan, slot);
    pcDialogButtonsBegin(&windows[0], texts[TEXT]);
    return at;
}

/* The printer's call for slot's symbol at `at`: it shows the code (c, id). */
static void shows(const char* name, int window, const u8* at, int slot, u16 wantC, s32 wantId) {
    u16 c = symbolOf(slot)->c;
    s32 id = symbolOf(slot)->id;

    pcDialogButtonChar(&windows[window], at, &c, &id);
    EXPECTF(c == wantC && id == wantId, "%s, slot %d: %02X %02X, expected %02X %02X", name, slot, c, (unsigned)id,
            wantC, (unsigned)wantId);
}
static void showsSlot(const char* name, int window, const u8* at, int slot, int shown) {
    shows(name, window, at, slot, symbolOf(shown)->c, symbolOf(shown)->id);
}
static void changes(const char* name, const u8* at, int slot) { showsSlot(name, 0, at, slot, 3 - slot); }
static void stays(const char* name, const u8* at, int slot) { showsSlot(name, 0, at, slot, slot); }

/* ---- the cases ---------------------------------------------------------------------------- */

static void step(const char* name, const u8* s, s32 bytes, s32 character) {
    s32 printed = -1;
    s32 n = pcDialogStep(s, &printed);

    EXPECTF(n == bytes, "step, %s: %d bytes, expected %d", name, n, bytes);
    EXPECTF(printed == character, "step, %s: printed %d, expected %d", name, printed, character);
}

static void steps(void) {
    static const u8 escapes[16] = {3, 3, 3, 4, 2, 3, 3, 3, 3, 3, 3, 2, 3, 3, 3, 3};
    char name[32];

    reset(0);
    step("the end", (const u8[4]){0}, 0, 0);
    for (u8 code = 1; code <= 3; code++) {
        snprintf(name, sizeof name, "code %d", code);
        step(name, (const u8[4]){code, 0x61}, 1, 0);
    }
    for (u8 code = 0; code < 16; code++) {
        snprintf(name, sizeof name, "0F %02X", code);
        step(name, (const u8[4]){0xF, code, 0x61, 0x61}, escapes[code], 0);
    }
    step("the first one-byte character", (const u8[4]){4, 0x61}, 1, 1);
    step("the one below the escapes", (const u8[4]){0xE, 0x61}, 1, 1);
    step("the one above the escapes", (const u8[4]){0x10, 0x61}, 1, 1);
    step("the last one-byte character", (const u8[4]){LEAD - 1, 0x61}, 1, 1);
    step("the first two-byte character", (const u8[4]){LEAD, 0x61}, 2, 1);
    step("FF C5, no glyph brought", (const u8[4]){0xFF, 0xC5, 0x61}, 2, 1);
    glyphBrought = 1;
    step("FF C5, a glyph brought", (const u8[4]){0xFF, 0xC5, 0x61}, 3, 1);
    step("FF FF, not a brought glyph", (const u8[4]){0xFF, 0xFF, 0x61}, 2, 1);
    step("FE C5, not a brought glyph", (const u8[4]){0xFE, 0xC5, 0x61}, 2, 1);
}

/* What stands around the symbol. After an escape the word is before it: a scan that steps wrong over the escape misses
 * the symbol and sees only the rest of the text, or takes an operand for the same symbol. */
static void surroundings(void) {
    static const struct {
        const char* name;
        const char* plan;
        int changed;
    } cases[] = {
        {"the first character", "@Sxw", 1},
        {"the last character", "wx@S", 1},
        {"a new line, then the same symbol", "@SnSw", 1},
        {"the same symbol, then a new line", "Sn@Sw", 1},
        {"another symbol after it", "wx@SO", 1},
        {"another symbol before it", "wO@S", 1},
        {"half the same code after it", "wx@SH", 1},
        {"half the same code before it", "wH@S", 1},
        {"after 0F 05 00", "w5@S", 1},
        {"after 0F 03", "w3@S", 1},
        {"after 0F 04", "w4@S", 1},
        {"after 0F 0B", "we@S", 1},
        {"no word", "x@Sx", 0},
        {"the same symbol before it", "S@Sxw", 0},
        {"the same symbol after it", "@SSxw", 0},
    };

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        for (int slot = 0; slot < 4; slot++) {
            reset(0);
            const u8* at = begin(cases[i].plan, slot);
            if (cases[i].changed) changes(cases[i].name, at, slot);
            else stays(cases[i].name, at, slot);
        }
    }
}

/* One condition at a time on a symbol that changes without it. */
static void conditions(void) {
    for (int slot = 0; slot < 4; slot++) {
        reset(0);
        const u8* at = begin("wx@Sxw", slot);
        changes("no condition", at, slot);

        windows[0].m10_flags = 0x80;
        stays("a sub-string", at, slot);
        windows[0].m10_flags = 0xFF7F;
        changes("every flag but the sub-string's", at, slot);
        windows[0].m10_flags = 0;

        textBanks = NULL;
        stays("no text banks", at, slot);
        textBanks = banks;
        banks[0xC4 / 4] = NULL;
        stays("no face-button bank", at, slot);
        banks[0xC4 / 4] = faceBank;

        mapped[slot] = slot;
        stays("mapped to itself", at, slot);
        mapped[slot] = 3 - slot;

        changes("no condition again", at, slot);
    }
}

/* The word: what follows the symbol, of one byte or two, in slot 0's string, and the US text's spelled ones. */
static void words(void) {
    for (int first = 0; first < 2; first++) {
        for (int slot = 0; slot < 4; slot++) {
            reset(first);
            changes("the strings' word", begin("x@Sxw", slot), slot);
            stays("the strings' word cut short", begin("x@Sxw-", slot), slot);
#if !VERSION_JP
            changes("the spelled word, small b", begin("x@Sxb", slot), slot);
            changes("the spelled word, capital B", begin("x@SxB", slot), slot);
#else
            stays("the US spelled word, small b", begin("x@Sxb", slot), slot);
            stays("the US spelled word, capital B", begin("x@SxB", slot), slot);
#endif
            stays("the spelled word cut short, small b", begin("x@Sxb-", slot), slot);
            stays("the spelled word cut short, capital B", begin("x@SxB-", slot), slot);
        }
    }
}

/* What is before the symbol counts only with the window's record of this text. */
static void records(void) {
    static const struct {
        const char* name;
        int window, place; /* whose record, of which text */
        int seen;
    } cases[] = {
        {"no record", -1, 0, 0},
        {"another window's record", 1, TEXT, 0},
        {"a record of an earlier text", 0, EARLIER, 0},
        {"a record of a later text", 0, LATER, 0},
        {"its record", 0, TEXT, 1},
    };
    char name[80];

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        for (int slot = 0; slot < 4; slot++) {
            const int seen = cases[i].seen;
            reset(0);
            put(EARLIER, "wx@S", slot);
            put(LATER, "wx@S", slot);
            if (cases[i].window >= 0) pcDialogButtonsBegin(&windows[cases[i].window], texts[cases[i].place]);

            snprintf(name, sizeof name, "%s, the word before it", cases[i].name);
            showsSlot(name, 0, put(TEXT, "wx@S", slot), slot, seen ? 3 - slot : slot);
            snprintf(name, sizeof name, "%s, the same symbol before it", cases[i].name);
            showsSlot(name, 0, put(TEXT, "S@Sxw", slot), slot, seen ? slot : 3 - slot);
            snprintf(name, sizeof name, "%s, the word after it", cases[i].name);
            changes(name, put(TEXT, "x@Sxw", slot), slot);
            snprintf(name, sizeof name, "%s, the same symbol after it", cases[i].name);
            stays(name, put(TEXT, "x@SSxw", slot), slot);
        }
    }
}

/* The word is before the symbol: it changes in the windows that have a record of the text, `without` aside. */
static void recorded(const char* name, const u8* at, int slot, int count, int without) {
    char window[80];

    for (int i = 0; i < count; i++) {
        snprintf(window, sizeof window, "%s, window %d", name, i);
        showsSlot(window, i, at, slot, i == without ? slot : 3 - slot);
    }
}

static void manyWindows(void) {
    EXPECT(PC_BUTTON_TEXTS == 8);
    for (int slot = 0; slot < 4; slot++) {
        reset(0);
        const u8* at = put(TEXT, "wx@S", slot);
        put(LATER, "wx@S", slot);
        for (int i = 0; i < PC_BUTTON_TEXTS; i++) pcDialogButtonsBegin(&windows[i], texts[TEXT]);
        recorded("eight windows", at, slot, PC_BUTTON_TEXTS, -1);

        pcDialogButtonsBegin(&windows[3], texts[LATER]);
        recorded("window 3 began another text", at, slot, PC_BUTTON_TEXTS, 3);
        pcDialogButtonsBegin(&windows[3], texts[TEXT]);
        recorded("window 3 began this text again", at, slot, PC_BUTTON_TEXTS, -1);

        pcDialogButtonsBegin(&windows[PC_BUTTON_TEXTS], texts[TEXT]);
        recorded("a ninth window", at, slot, PC_BUTTON_TEXTS + 1, 0);
    }
}

static void newSymbols(void) {
    static const int pair[4] = {1, 0, 3, 2};
    static const int outside[] = {-1, 4, 7};
    char name[64];

    for (int swapped = 0; swapped < 2; swapped++) {
        const char* pictures = swapped ? ", pictures swapped" : "";
        for (int slot = 0; slot < 4; slot++) {
            reset(0);
            picturesSwapped = swapped;
            const u8* at = begin("wx@S", slot);
            for (int to = 0; to < 4; to++) {
                mapped[slot] = to;
                snprintf(name, sizeof name, "mapped to slot %d%s", to, pictures);
                showsSlot(name, 0, at, slot, swapped ? pair[to] : to);
            }
            for (size_t i = 0; i < sizeof outside / sizeof outside[0]; i++) {
                mapped[slot] = outside[i];
                snprintf(name, sizeof name, "mapped to slot %d%s", outside[i], pictures);
                shows(name, 0, at, slot, padText[slot][0], padText[slot][1]);
            }
        }
    }
}

int main(void) {
    steps();
    surroundings();
    conditions();
    words();
    records();
    manyWindows();
    newSymbols();
    if (failures != 0) {
        fprintf(stderr, "dialogbuttonstest: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("dialogbuttonstest: %d checks passed\n", checks);
    return 0;
}
