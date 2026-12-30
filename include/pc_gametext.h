#ifndef PC_GAMETEXT_H
#define PC_GAMETEXT_H

/*
 * The game's text from another source (port/src/system/gametext.h), as the
 * game C sees it: src/main/dialog.c asks here before it takes a string, a
 * window size or a glyph from its own data. Nothing is asked while every
 * category's text is the disc's (pcGameTextOn 0): default play is untouched.
 */

#include <common.h> /* <>: the including engine's own (engine/include forwards here) */

extern int pcGameTextOn;

/* Read the player's choices (the game's text bundle is in: setupPrintDialogTextVar). */
void pcGameTextInit(void);

/* Entry `index` of the text table at `table` from the chosen source, in the
 * running font's codes; NULL: the table's own. */
u8* pcGameTextString(u8* table, s32 index);

/* Online, the game waits for dialogue including any names inserted as it prints.
 * Labels printed in one pass keep the player's language. */
int pcGameTextDiscDialogue(void);

/* Display spelling of a party member. The stored name is never modified. */
u8* pcGameTextPartyName(s32 member, u8* saved);

/* Compare names in the running release's codes, folding ASCII case in UTF-8.
 * Original bytes break ties and decide when either text cannot be decoded. */
s32 pcGameTextCompare(const u8* a, const u8* b);

/* Item descriptions in menu file 2, member 15 (items) or 42 (shop). */
u8* pcGameTextItemDescription(u8* table, s32 index, s32 member);

/* A field dialogue's window size from the chosen source (which 0: width,
 * 1: height); -1: the table's own. */
s32 pcGameTextWindow(u8* table, s32 index, s32 which);

/* A successfully supplied pack entry with windows=pack/grow owns its window
 * size, ahead of field-script overrides. Native layout keeps the script's. */
s32 pcGameTextWindowOverridesScript(u8* table, s32 index);

/* A field dialogue's text width (its window's, a portrait's part left out:
 * `width`) for the text the game is given: wider by what the player's
 * spellings of names lengthen its longest line, `most` at most (the screen's
 * room), else `width` (system/gametext.h "names"). */
s32 pcGameTextFitWidth(u8* table, s32 index, s32 width, s32 most);

/* Grow a scripted battle window for a replacement line. Widths count four
 * pixels each. Allow up to four rows, or pass NULL to keep the script's rule. */
s32 pcGameTextBattleWindow(u8* table, s32 line, s32 width, s32 most, s32* rows);

/* A field window keeps a height taller than the 4 lines the game forces on
 * portrait and fixed windows: its text is Megera's Russian, whose field code
 * makes 4 the least height there. `supplied`: the source gave the window
 * (pcGameTextWindowOverridesScript), else the running disc's text is shown. */
s32 pcGameTextTallWindows(s32 supplied);

/* At `s` (FF C0..FE xx, codes no disc uses): a glyph the source brought (the
 * other release's font, a pack's): its 11 rows of the dialogue font's format,
 * and its width in 4-pixel units; NULL when `s` is not one. */
const u16* pcGameTextGlyph(const u8* s, u16* width);

/* 737's Chinese patch (J2C 1.21) packs its font's glyphs in 13 bytes, the
 * dialogue font's are 22 (11 rows of u16): three groups of a byte of high bits
 * (two a row, lowest first) and then four, four and two row bytes make ten
 * rows, each its byte and the two high bits as the row's bits 15-14; the
 * eleventh row stays empty. Its header's +6 (where the lead pages start)
 * counts packed glyphs: (lead - first) * 13, where a retail font's is * 22.
 * Its printer unpacked each glyph as it drew it; the port's does the same with
 * this, and system/gametext_disc.c unpacks a whole font with it. */
static inline int pcFontPacked(int lead, int pages, int first) {
    return lead > first && pages == (lead - first) * 13;
}
static inline void pcFontUnpackGlyph(const u8* packed, u16 rows[11]) {
    int k = 0, r = 0, group, i;
    for (group = 0; group < 3; group++) {
        unsigned high = packed[k++];
        for (i = 0; i < 4 && r < 10; i++, r++, high >>= 2) rows[r] = (u16)(packed[k++] | (high & 3) << 14);
    }
    rows[10] = 0;
}

/* First-page glyphs from pcFontNarrowFrom up to pcFontNarrowTo print narrow
 * too (getDialogFontCharacterWidth): the running disc's code makes them so,
 * as Megera's Russian does its Cyrillic lower case; none on other discs. */
extern u16 pcFontNarrowFrom, pcFontNarrowTo;

/* The table the world map prints its place names from, given the world
 * file's (worldmapFile1Buffer_1C): on 737's Chinese discs the kernel bundle's
 * 25th member, as the patch's getDialogParamPointer hook gives (its world
 * files keep the Japanese names); else `table`. */
u8* pcGameTextWorldPlaces(u8* table);

/* A member the game decompresses (mallocAndDecompress): the menus' or the
 * battle's word pictures (or their sprite table) from the chosen source when
 * the player opted in, in a heap block of `flags`; NULL: the disc's. */
u8* pcGameTextMember(void* src, s32 flags);

/* IDs of the status labels in a translated menu font. Returns 0 for a
 * font that uses the running game's own IDs. */
enum { PC_STATUS_LABEL_COUNT = 48 };
int pcGameTextStatusLabels(const void* font, s32 labels[PC_STATUS_LABEL_COUNT]);

/* A pack that prints proportionally (its pack.ini's opt-in) gave a text:
 * the printer asks pcGameTextPrint for each glyph. 0 until then. */
extern int pcGameTextProportionalOn;
extern int pcGameTextWrapOn;

/* A window (DialogWindow18) starts printing `text` (the queue's next text,
 * renderString's): proportional when it is such a pack's. */
void pcGameTextBegin(const void* window, const u8* text);

/* Weak for callers only (as pc_backlog.h): gametext.c defines PC_GAMETEXT_DEFINE
 * so Windows LTO keeps the strong definition. */
#ifdef PC_GAMETEXT_DEFINE
#define PC_GAMETEXT_WEAK
#else
#define PC_GAMETEXT_WEAK __attribute__((weak))
#endif

/* Measure every page before opening. Widths exclude the portrait and borders. */
s32 pcGameTextRoomWidth(u8* table, s32 line, s32 index, s32* x, s32 y, s32 width, s32 height,
                        s32 portrait) PC_GAMETEXT_WEAK;
s32 pcGameTextBoxWidth(u8* table, s32 line, s32 width, s32 most, s32 battle) PC_GAMETEXT_WEAK;

/* Plan at a page clear, latch the visible prefix after each ordinary
 * printer step and upload it just before drawing the matching sprites. */
void pcGameTextLiveBegin(void* window) PC_GAMETEXT_WEAK;
int pcGameTextLiveImage(void* window) PC_GAMETEXT_WEAK;
void pcGameTextLiveDraw(void* window) PC_GAMETEXT_WEAK;
void pcGameTextLiveArrow(void* window, s32* x, s32* y) PC_GAMETEXT_WEAK;

/* Record the table (0: room, 1: battle event, 2: world map) and script line
 * opened in `window` at `text` so shared offsets and identical pack entries
 * keep their own line. */
void pcGameTextWindowLine(const void* window, const u8* text, s32 table, s32 line) PC_GAMETEXT_WEAK;

/* A grown pack window: move a fitting word to the next line at whitespace.
 * Updates text/cursor and returns 1 when the printer should advance its line. */
s32 pcGameTextWrap(const void* window, u8** text, s16* cursorX, s32 width);
/* Available field text columns after reserving a portrait's area. Applied
 * only to opted-in grown windows; other text keeps its native width. */
void pcGameTextFieldWindow(const void* window, s32 width);
s32 pcGameTextPrintWidth(const void* window, s32 width);

/* Print a glyph (11 rows; NULL: one the game draws itself, as a button's, at
 * a whole unit) of `units` (2 or 3) proportionally into the window's line
 * image (stride in words, plane odd), moving *cursorX (4-pixel units: what
 * the game measures with) past it. 1 printed, 0 not this window's (the
 * game prints it), -1 past `width` (the cursor moved past it: the next line
 * takes the glyph, as with the game's own print). */
s32 pcGameTextPrint(const void* window, const u16* glyph, s32 units, u16* image, s32 stride, s32 odd, s16* cursorX,
                    s32 width);

#endif
