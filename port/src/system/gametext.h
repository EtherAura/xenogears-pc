#ifndef PORT_SYSTEM_GAMETEXT_H
#define PORT_SYSTEM_GAMETEXT_H

/*
 * The game's text from another source than the disc in the drive, by
 * category (xg-htn.35.22; the user's choice: one per category):
 *
 *   dialogue      field dialogue (each field's section 7: texts and window
 *                 sizes), the world map's place texts and scripted battle dialogue
 *   battle        enemy and attack names, the battle's item names and labels
 *   menus         the menu's labels and descriptions (10/xx)
 *   names         the kernel's names (01/07): items, weapons, accessories,
 *                 deathblows, chi, Gear parts
 *
 * Sources (settings.ini text_dialogue, text_battle, text_menus, text_names;
 * XG_TEXT_<CATEGORY> overrides):
 *   disc          the disc in the drive (default): nothing is looked up
 *   other         the other release's disc: Japanese text on the US build,
 *                 English on the JP build (text_other_disc1/2, else the
 *                 Japanese discs of F1 > Audio on the US build, else an image
 *                 beside the game's discs)
 *   image         a text image (text_image1/2): a translation patch (PPF,
 *                 xdelta...) the player applied to their own image. The game
 *                 runs from the verified image as always (a patched image fails
 *                 system/gamedata.c's check: patches change code modules too);
 *                 the text image is only read, as the other release's disc is:
 *                 its text tables, window sizes and font (the glyphs a patch
 *                 added come along). A patch's code (a variable-width font, a
 *                 longer window's code) does not apply: its text shows in the
 *                 game's own printer. Texts with codes the printer does not
 *                 know, and fields whose scripts the patch changed, keep the
 *                 disc's text.
 *   pack:<id>     a text pack in <save folder>/packs/<id>/ (gametext_pack.c)
 *
 * How a text is found (src/main/dialog.c asks: pcGameTextString, include/
 * pc_gametext.h): a table the game reads is the current field's dialogue
 * (field.c's rawFieldDialogBundle, checked against the retail field's), or
 * one of the disc's other text tables, known by a fingerprint (its header and
 * first entry) from the retail images. The same table of the source gives
 * the entry of the same index, for a field only where the two releases'
 * scripts open their dialogue windows with the same texts in the same order
 * (measured, US and JP: 920 of 935 fields; the others keep the disc's text),
 * for another table only where it has as many entries as the running one
 * (gtTableFits: all but battle set 152, which keeps the disc's text). Its
 * glyphs become the running font's where that font has the same picture
 * (kana, Latin, signs), else codes FF C0..FE xx (no disc has them) that bring
 * the source font's glyph along (pcGameTextGlyph). Anything that does not
 * check out keeps the disc's text, never blank.
 */

#include <stddef.h>
#include <stdint.h>

#include "gametext_second.h"

enum { GT_DIALOGUE, GT_BATTLE, GT_MENUS, GT_NAMES, GT_CATEGORIES };
enum { GT_SOURCE_DISC, GT_SOURCE_OTHER, GT_SOURCE_IMAGE, GT_SOURCE_PACK };

/* ---- the settings (gametext.c) ---------------------------------------------------------- */

void gameTextInit(void);                   /* read the settings (main.c, or on first use) */
int gameTextSource(int category);          /* GT_SOURCE_* */
const char* gameTextPack(int category);    /* the pack's id for GT_SOURCE_PACK */
void gameTextSetSource(int category, int source, const char* pack); /* and settings.ini */
/* Apply one choice to every category, word pictures and movie subtitles. */
void gameTextSetLanguage(int source, const char* pack);
int gameTextLanguage(void); /* source, or -1 for a custom combination */
int gameTextWholeSource(void); /* the same whatever the movies' subtitles are */
/* Exchange the dialogue's source with secondTextSource(). On Custom only the
 * categories following dialogue move. Zero if a setting is locked. */
int gameTextSwapLanguage(const char* second);
/* The configured pair in menu order, even while the live shortcut has
 * exchanged the two. The alternate is empty when there is no second source. */
void gameTextDialogueSources(char primary[80], char alternate[80]);
/* The game's discs are a translation's (cd/verify.h CdImageInfo: its name and language) or not (NULL): the first
 * time a translation's start the game, or are chosen to, the game's text becomes the disc's and the movie captions
 * its language's (shown where its movies have no subtitles of their own); later choices stay. Other discs give back
 * the choices from before: every category's source and pack, the pictures with text, the movies' video, the subtitle
 * track and the caption language (settings disc_language, disc_language_saved, disc_language_choices). */
void gameTextFollowDisc(const char* name, const char* language);
int gameTextOtherDiscs(void); /* verified disc mask, refreshed when the selector opens */
int gameTextPackHasMovies(void);
const char* gameTextCategoryKey(int category); /* "dialogue", ... */
const char* gameTextOtherRegion(void);     /* "JP" on the US build, "US" on the JP build */
/* A line for F1: where the source's text comes from, or why it cannot. */
const char* gameTextStatus(int category);
/* text_image1/2 changed (F1): read again. */
void gameTextImageChanged(void);
/* Counts since the source was chosen: texts given, texts that kept the disc's. */
void gameTextCounts(int category, int* given, int* kept);
/* Pictures with text (gametext_picture.c): the menus' and the battle's word
 * pictures from the category's source too (text_<category>_pictures, off by
 * default; the next time the game loads them: a menu opened, a battle). */
int gameTextHasPictures(int category);
int gameTextPictures(int category);
void gameTextSetPictures(int category, int on);
/* The category's source is a pack: its opt-ins (pack.ini: print=, windows=). */
typedef struct GtLayout GtLayout;
int gameTextPackLayout(int category, GtLayout* out);

/* ---- the line a window shows, for the second language (secondtext.c) ------------------------ */

/* The table a line stands in. */
enum { SECOND_ROOM, SECOND_BATTLE, SECOND_PLACE };
/* The line that begins at `start`, as the game's printer was given it: its number in the table and which one,
 * or -1: the port's own text, one whose place several lines share, or one given in another run (a state's). */
int gameTextLineAt(const uint8_t* start, int* table);
/* As gameTextLineAt, using the script line recorded for `window` at `start` when known (handles shared offsets
 * and identical pack lines in separate windows). */
int gameTextWindowLine(const void* window, const uint8_t* start, int* table);
/* A plain text window keeps only the printer's position. Its latest start,
 * or NULL if forgotten. A smaller age means it opened more recently. */
const uint8_t* gameTextWindowStart(const void* window, int* age);
/* The start of the line the printer stands in at `at` (resting: at its end), for a window whose own is forgotten (a
 * state was loaded since), or NULL where that is not certain. */
const uint8_t* gameTextStartAround(const uint8_t* at, int resting);
/* What is noted of the open windows and their lines is in no state. Photo mode goes back to the moment it opened at:
 * the notes of that moment, kept and put back. */
void gameTextNotesKeep(void);
void gameTextNotesBack(void);
/* The waits and closes of the text at `start`, up to its first close; in *before those the printer is behind,
 * where it stands at `at`. One it rests at is not behind it yet. */
int gameTextWaits(const uint8_t* start, const uint8_t* at, int resting, int* before);
/* At a printed glyph, count page breaks only. A close starts no new page. */
int gameTextPageBreaks(const uint8_t* start, const uint8_t* at, int* before);
/* The lines with something on them under a window's row `last` (0: its first), on the page the text at `start` ends
 * with: the window shows `rows` lines, the last ones of a longer page. */
int gameTextLinesUnder(const uint8_t* start, int rows, int last);
/* The category's text comes from this source now ("disc", "other", "image", "pack:<id>"). */
int gameTextSourceIs(int category, const char* source);

/* Inside the text system (gametext.c), for gametext_picture.c. */
typedef struct GtImage GtImage;
typedef struct GtPack GtPack;
unsigned gtGeneration(void);            /* changes with any source */
int gtCurrentDisc(void);                /* 1 or 2 */
GtImage* gtRetailImage(int disc);       /* the running release's */
GtImage* gtCategoryImage(int category, int disc); /* its source's image (other, text image), or NULL */
GtPack* gtCategoryPack(int category);   /* its source's pack, or NULL */

/* ---- images (gametext_disc.c): read-only, never the drive's -------------------------------- */

GtImage* gtImageOpen(const char* path, char* why, size_t size);
void gtImageClose(GtImage* image);
const char* gtImagePath(const GtImage* image);
const char* gtImageRegion(const GtImage* image); /* "US" or "JP" */
int gtImageAtelierFrench(const GtImage* image);
int gtImageJ2cChinese(const GtImage* image); /* 737's Chinese patch (cd/verify.c) */
/* 737's Chinese patch prints every world map configuration's place names from the kernel bundle's 25th member (its
 * hook at 0x80018100 in 00/02 swaps worldmapFile1Buffer_1C's table for it; the world files keep the Japanese), so
 * that member is no kernel table there. */
#define GT_J2C_WORLD_MEMBER 25
int gtImageMegeraRussian(const GtImage* image); /* Megera's Russian discs (cd/verify.c) */
/* Megera's executable gives its Cyrillic lower case (first-page codes 93 to B6) the narrow width: its
 * getDialogFontCharacterWidth jumps to a check of its own at 0x800180FC, after the game's. */
#define GT_MEGERA_NARROW_FROM 0x93
#define GT_MEGERA_NARROW_TO 0xB7
uint64_t gtImageIdentity(GtImage* image); /* release, disc, file table, directories and font: a copy has the same */
int gtImageDisc(const GtImage* image);           /* 1 or 2 */
int gtImageRelease(const GtImage* image);        /* unpatched disc */
const char* gtImageLanguage(const GtImage* image); /* a known translation's text language, else NULL */
uint8_t* gtImageFile(GtImage* image, int dir, int file, int* size); /* malloc'd; NULL: none */
uint8_t* gtLzss(const uint8_t* src, int size, int* outSize);       /* malloc'd; NULL: no stream */
uint8_t* gtFieldSection(GtImage* image, int field, int section, int* size);
uint8_t* gtImageFont(GtImage* image, int* size); /* 01/06, decompressed (737's Chinese patch: its own, unpacked) */
/* The nine distinct party names from the initial game state, in the disc font's codes. */
enum { GT_PARTY_MEMBERS = 9, GT_PARTY_BYTES = 21 };
void gtImagePartyNames(GtImage* image, uint8_t out[GT_PARTY_MEMBERS][GT_PARTY_BYTES]);
uint8_t* gtFontUnpackJ2c(const uint8_t* packed, int size, int* outSize); /* 13-byte glyphs to 22; malloc'd */
/* Member `member` (from 1) of an offset bundle file, as stored (malloc'd),
 * its size in *size; the GT_MEMBER_SLACK bytes after it in the file follow
 * (zeros past the file's end): an LZSS member may read into them. */
#define GT_MEMBER_SLACK 64
uint8_t* gtImageMember(GtImage* image, int dir, int file, int member, int* size);

/* A text table: u32 header, u16 offsets from +4, the texts. */
typedef struct {
    const uint8_t* base;
    int size, count;
} GtTable;
int gtTableParse(const uint8_t* base, int size, GtTable* out); /* 1: a valid table */
int gtTableParseAnyOrder(const uint8_t* base, int size, GtTable* out); /* offsets may go back */
int gtImageTableParse(const GtImage* image, const uint8_t* base, int size, GtTable* out); /* the image's rule */
/* The source's table numbers its texts as a running table of `entries` does
 * (as many entries; battle set 152 does not: gametext_disc.c). */
int gtTableFits(int entries, const GtTable* source);
const uint8_t* gtTableEntry(const GtTable* table, int index, int* length);
/* A field's table: its entries' window sizes (width, height), NULL when they run past its size. */
const uint8_t* gtTableWindowSizes(const GtTable* table);
/* Its fingerprint: the header and offsets (to 132 bytes) and the first
 * entry up to its end code (256 bytes at most). size < 0: unknown (a
 * table in the game's memory). */
uint64_t gtFingerprint(const uint8_t* base, int size);

/* The disc's text tables but the fields', by key. */
enum {
    GT_KIND_KERNEL, GT_KIND_MENU, GT_KIND_BATTLE_COMMON, GT_KIND_BATTLE_SET, GT_KIND_WORLD,
    GT_KIND_BATTLE_EVENT, GT_KINDS
};
typedef struct {
    int kind, file, member; /* the file in its kind's directory; the bundle member (from 1) or 0 */
} GtKey;
int gtKeyCategory(const GtKey* key); /* GT_* or -1 (a table no category takes: the code table, buttons) */
typedef void (*GtVisit)(void* user, const GtKey* key, const uint8_t* table, int size);
int gtImageTables(GtImage* image, GtVisit visit, void* user); /* the number visited */
uint8_t* gtImageTable(GtImage* image, const GtKey* key, int* size); /* malloc'd from the table's start */

/* ---- fonts and text (gametext_font.c) ---------------------------------------------------- */

typedef struct {
    const uint8_t* data;
    int size;
    int lead, first, narrow, narrow2, two, count; /* header +4, +12, +8, +10, +6/22; glyphs */
    int narrowFrom, narrowTo;                     /* first-page glyphs [from, to) narrow too (an image's code) */
    const uint8_t* bits;                          /* the glyphs, 22 bytes each */
} GtFont;
int gtFontParse(const uint8_t* data, int size, GtFont* out);
int gtFontDecode(const GtFont* font, const uint8_t* s, int* length); /* glyph index; -1 not a glyph */
int gtFontEncode(const GtFont* font, int index, uint8_t out[2]);     /* the code's length */
int gtFontWide(const GtFont* font, int index);
/* The widths the image's own code gives its font's glyphs, set in `font` (parsed from gtImageFont). */
void gtImageFontWidths(const GtImage* image, GtFont* font);

/* gametext.c lends the second reader a dialogue table or a pack. For a pack,
 * image and font give its default names. Free owned after reading. */
typedef struct {
    GtImage* image;
    const GtFont* font;
    GtImage* runningImage;
    GtFont running; /* this call's widths, sharing the game's glyphs */
    GtTable table;
    uint8_t* owned;
    const GtPack* pack;
    const char* packText;
    GtImage* otherImage;
    const GtFont* otherFont; /* optional fallback for a pack's letters */
    GtImage* textImage;
    const GtFont* textFont; /* already loaded, for picture comparison */
} GtSecondSource;
SecondReason gtSecondSource(const char* source, int disc, int room, int table, int line, GtSecondSource* out);

/* Source font slots: 0 the other release's, 1 a text image's, 2.. packs'.
 * Encoded text keeps immutable glyph snapshots across slot changes. */
enum { GT_BANK_OTHER, GT_BANK_IMAGE, GT_BANK_PACK, GT_BANK_FONTS = 8 };
void gtBankSetFont(int slot, const GtFont* font);
/* Encode a copied glyph and width; 0 if the bounded snapshot store is full. */
int gtBankEncodeGlyph(int slot, const GtFont* font, int index, uint8_t out[3]);
/* For each glyph of `from`, the same picture in `to` (-1: none); malloc'd. */
int16_t* gtFontEquivalents(const GtFont* from, const GtFont* to);

/* The bytes escape 0F k takes, as updateDialogTextImage steps over them: 03
 * has two operands, 04 none; 0B's one is read but not stepped over, so it is
 * the next character too (a 0 ends the text). 0: no escape of the printer's,
 * which never gets past it. */
static inline int gtEscapeLength(int k) {
    if (k < 0 || k > 0x0F) return 0;
    return k == 0x03 ? 4 : k == 0x04 || k == 0x0B ? 2 : 3;
}

/* The UTF-8 character at *s, which moves past it. Bytes that are not valid
 * UTF-8 (a stray or cut sequence, an overlong form, a surrogate, a value past
 * U+10FFFF) give 0x110000, which is no character, and *s moves one byte: a
 * font.map line leaves its glyph without a character, a pack's text or a
 * name's custom spelling keeps the disc's text. */
static inline unsigned gtNextUtf8(const char** s) {
    static const unsigned least[5] = {0, 0, 0x80, 0x800, 0x10000}; /* what needs that many bytes */
    const unsigned char* p = (const unsigned char*)*s;
    unsigned c = p[0];
    int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
    unsigned cp = n == 1 ? c : n == 2 ? c & 31 : n == 3 ? c & 15 : c & 7;
    int valid = n > 0;
    for (int i = 1; i < n && valid; i++) {
        valid = (p[i] & 0xC0) == 0x80; /* not so for the text's closing 0: nothing after it is read */
        cp = cp << 6 | (p[i] & 63);
    }
    if (!valid || cp < least[n] || (cp >= 0xD800 && cp < 0xE000) || cp > 0x10FFFF) {
        *s += 1;
        return 0x110000;
    }
    *s += n;
    return cp;
}

/* A text in `from`'s codes as `to`'s: control codes copied, glyphs mapped
 * (equiv) or brought along from bank slot `bank`. Returns the length with
 * its end code, 0 when the text does not check out (an unknown code). */
int gtTranscode(const uint8_t* src, int length, const GtFont* from, const int16_t* equiv, int bank,
                const GtFont* to, uint8_t* out, int cap);

/* The proportional print (print=proportional): a pen in pixels along a
 * line of the printer's 4-bit line image (two planes: even and odd lines). */
typedef struct {
    int px;  /* the next glyph's left outline */
    int end; /* one past the last pixel used */
    int ink; /* a glyph has ink on this line (blanks before it keep their width) */
} GtPen;
int gtGlyphInk(const uint16_t* glyph, int* first, int* last); /* its inked columns; 0: blank */
/* The word boundaries used by the dialogue printers and the disc sweep. */
enum { GT_GAP, GT_LETTER, GT_SIGN, GT_DASH, GT_JOIN, GT_ACCENT, GT_IDEOGRAPH };
int gtWordKind(const SecondItem* item);
int gtWordPart(const SecondItem* items, int count, int i);
int gtWordBreak(const SecondItem* items, int count, int i);
int gtWordMark(const SecondItem* items, int count, int i);
/* Move the pen over a glyph of `units` (the font's 2 or 3; NULL: a blank):
 * its left outline's pixel, -1 for a blank. */
int gtPenGlyph(GtPen* pen, const uint16_t* glyph, int units, int spacing, int space, int* first, int* last);
void gtDrawGlyph(uint16_t* image, int stride, int odd, int x, const uint16_t* glyph, int first, int last,
                 uint8_t* indices);
void gtClearColumns(uint16_t* image, int stride, int odd, int from, int to); /* pixels from..to, 13 rows */

/* ---- packs (gametext_pack.c) ------------------------------------------------------------- */

/* pack.ini's opt-ins (gametext_pack.c's header): the game's look without them. */
enum { GT_WINDOWS_NATIVE, GT_WINDOWS_PACK, GT_WINDOWS_GROW, GT_WINDOWS_SOURCE };
struct GtLayout {
    int proportional;   /* print=proportional */
    int windows;        /* GT_WINDOWS_* */
    int spacing, space; /* pixels between glyphs (1..3), a blank's (2..12) */
};
void gtLayoutParse(const char* ini, GtLayout* out);

/* Write the text of the images (a release's two discs; either may be NULL)
 * as a pack in `dir`: pack.ini and one UTF-8 file per kind; fieldOk and
 * tableOk (or NULL: all) say which fields' dialogue and which other tables
 * go in. */
typedef struct {
    int (*fieldOk)(int disc, int field, void* user);
    int (*tableOk)(int disc, const GtKey* key, const GtTable* table, void* user);
    void* user;
} GtExportFilter;
int gameTextExport(GtImage* disc1, GtImage* disc2, const char* dir, const char* name, const GtExportFilter* filter,
                   char* why, size_t size);
/* F1: the running release's text (which 0) or the other release's (1, only
 * the fields whose scripts fit this release's) as a pack in the pack folder:
 * <region>-<language>; its id in `id`. which 2: the text images' (a
 * translation patch) as image-<file name>, with their own font: a private
 * pack to edit, the image no longer needed. When the id is taken the new
 * pack is <id>-2, -3...: one that is there is never written to. */
int gameTextExportPack(int which, char* id, size_t idSize, char* why, size_t size);
int gtSameDialogue(GtImage* a, GtImage* b, int field);
void gtKeyName(const GtKey* key, int disc, char* out, size_t size); /* "kernel/1/23" ... */

/* <save folder>/packs (XG_PACK_DIR overrides; "none": no packs). */
const char* gtPackDir(void);
typedef void (*GtPackVisitor)(void* user, const char* id, const char* name);
void gtVisitPacks(GtPackVisitor visit, void* user);
int gtPackList(char ids[][64], char names[][128], int max);
GtPack* gtPackLoad(const char* id, char* why, size_t size);
const char* gtPackFind(const GtPack* pack, const char* key, int* w, int* h); /* its text, or NULL */
void gtPackFree(GtPack* pack);
int gtPackHasMovies(const GtPack* pack, int japanese);
const char* gtPackMovieCaption(const GtPack* pack, int japanese, int disc, int clip, int frame);
const char* gtPackName(const GtPack* pack);
const char* gtPackId(const GtPack* pack);
const char* gtPackLanguage(const GtPack* pack); /* language tag from pack.ini, or "" */
const char* gtPackRegion(const GtPack* pack);   /* whose tables its keys are: "US", "JP" */
const char* gtPackFontName(const GtPack* pack); /* the font of its <g:N>: "us", "jp", "pack" */
/* font=pack: its own font and its glyphs' characters (font.map); NULL: none. */
const GtFont* gtPackOwnFont(const GtPack* pack, const uint16_t** uni);
void gtPackLayout(const GtPack* pack, GtLayout* out);
const uint16_t* gtFontUnicode(const char* region, int* count); /* glyph -> code point (0 unknown) */
/* A retail release's ("US", "JP") text as UTF-8 (a new line as a space, the
 * crossed box as U+25A1): 0 when it holds a control code or a glyph with no
 * character (the extras' names; no image needed). */
int gtTextToUtf8(const char* region, const uint8_t* text, int max, char* out, int size);
/* The glyph of a release's font with that character (its first), or -1;
 * *wide: 12 pixels (else 8). */
int gtUnicodeGlyph(const char* region, unsigned codepoint, int* wide);
int gtGlyphWide(const char* region, int glyph); /* 12 pixels wide (else 8) */

typedef struct {
    const GtFont* to;          /* the running font */
    const uint16_t* toUni;
    int toUniCount;
    const GtFont* bankFont;    /* a font whose glyphs come along (or NULL) */
    const uint16_t* bankUni;
    int bankUniCount, bankSlot;
    int gIsTo;                 /* <g:N> are the running font's glyphs (else the bank font's) */
    int bankFirst;             /* a character the bank font has comes from it (a pack's own font) */
    const int16_t* bankEquiv;  /* a bank glyph drawn as the running font's (the same picture), or NULL */
} GtEncode;
/* Read one tag at '<', advancing text. It gives length bytes, a literal
 * character (lt/gt/at), or a glyph index. No font or game state needed. */
typedef struct {
    uint8_t codes[4];
    int length;
    unsigned character;
    int glyph;
} GtPackTag;
int gtPackTag(const char** text, GtPackTag* out, int strict);
/* A pack's text as codes; 0 when it does not check out. */
int gtPackEncode(const char* text, const GtEncode* enc, uint8_t* out, int cap);

/* ---- pictures with text (gametext_picture.c) ----------------------------------------------- */

/* Write the release's pictures with text as indexed PNGs in <dir>/pictures
 * (disc 2's where they differ), plus commented sprite-placement templates;
 * returns the number of PNGs written. */
int gtPictureExport(GtImage* disc1, GtImage* disc2, const char* dir, int sourceMembers);
enum { GT_PICTURE_TIMS, GT_PICTURE_TEXTURES, GT_PICTURE_SPRITES };
#define GT_PICTURE_MEMBER_MAX (2u * 1024u * 1024u)
/* Private image packs retain picture geometry/palettes as well as PNGs.
 * Snapshots bind to the running disc member and validate the whole payload. */
uint8_t* gtPictureSnapshot(const uint8_t* base, int baseSize, const uint8_t* data, int size,
                           int kind, int* outSize);
uint8_t* gtPictureRestore(const uint8_t* base, int baseSize, const uint8_t* file, int size,
                          int kind, int* outSize);
/* Optional sprite placement (gametext_sprite.c). The table is the running
 * disc's decompressed font/sprite table. Layout rows change only draw x/y.
 * A NULL result with empty why means no active overrides; any invalid row
 * rejects the whole layout. Returned data/text is malloc'd. */
#define GT_SPRITE_LAYOUT_MAX (256u * 1024u)
uint64_t gtSpriteFingerprint(const uint8_t* table, int size);
uint8_t* gtSpriteLayoutApply(const uint8_t* table, int size, const char* text, size_t length,
                            int* outSize, char* why, size_t whySize);
char* gtSpriteLayoutTemplate(const uint8_t* table, int size, int* length);
/* An 8-bit indexed PNG (RGBA palette); a font's glyphs as a sheet in dir/name. */
int gtPngWrite(const char* path, int w, int h, const uint8_t* indices, const uint8_t (*palette)[4], int colors);
int gtFontSheet(const GtFont* font, const char* dir, const char* name);

/* ---- a text image's pack (gametext_pack.c) ---------------------------------------------- */

/* A font's glyphs as characters by `base`'s: the same picture, or redrawn in
 * the same place (malloc'd, font->count entries, 0 unknown). */
uint16_t* gtDerivedUnicode(const GtFont* font, const GtFont* base, const uint16_t* baseUni, int baseUniCount);
/* The text of a text image (a translation patch) as a pack with its own font
 * (font.bin, font.map, font.png; pack.ini font=pack, windows=source):
 * characters known by the base font's pictures, the rest <g:N> of the pack's
 * font. Source window sizes retain the game's script precedence. */
int gameTextExportImage(GtImage* disc1, GtImage* disc2, const GtFont* base, const uint16_t* baseUni, int baseUniCount,
                        const char* dir, const char* name, const GtExportFilter* filter, char* why, size_t size);

/* ---- names (gametext_names.c) ------------------------------------------------------------- */

/*
 * The names a fan retranslation spells otherwise than the original English
 * release, each as the player wants it (xg-1p6wc, xg-c8cch): per name the
 * disc's spelling (nothing changes), the original release's (settings.ini
 * name_<key> 1: on a retranslation or the Japanese release), the Japanese release's
 * (3: its letters, from its disc where the running font has none) or the
 * player's own (4, the spelling in name_<key>_custom). 2, which earlier
 * releases offered, is the disc's.
 *
 * No spelling is the port's own: each is read off a disc (gtNamesEntry), the
 * running one's from it, the original release's from its own US discs, the
 * Japanese release's from its discs; a choice whose discs are not there is
 * none (the disc's spelling stays). pcGameTextString replaces literal names
 * in text tables. Party names also appear as references to a character slot:
 * pcGameTextPartyName resolves those at display time, leaving saves alone.
 */
enum { GT_NAMES_PEOPLE, GT_NAMES_PLACES, GT_NAMES_TERMS, GT_NAMES_GEARS, GT_NAMES_PARTY, GT_NAMES_GROUPS };
enum { GT_NAME_DISC, GT_NAME_ORIGINAL, GT_NAME_RETRANSLATION, GT_NAME_JAPANESE, GT_NAME_CUSTOM, GT_NAME_CHOICES };
#define GT_NAME_PRESETS GT_NAME_CUSTOM /* the choices a preset gives every name: all but the player's own */
#define GT_NAME_CUSTOM_MAX 31          /* bytes of UTF-8 in a spelling of the player's own */
/* The tables a spelling is changed in (a name the world map spells otherwise than the dialogue). */
enum { GT_SCOPE_FIELD = 1, GT_SCOPE_WORLD = 2, GT_SCOPE_BATTLE = 4, GT_SCOPE_MENUS = 8, GT_SCOPE_NAMES = 16,
       GT_SCOPE_OTHER = 32 }; /* the text came from the other release */
/* The texts spellings are read from: the original US release's discs, a retranslated disc's, the Japanese
 * release's. */
enum { GT_RELEASE_US, GT_RELEASE_RETRANSLATED, GT_RELEASE_JP, GT_RELEASES };

int gtNamesCount(void);
const char* gtNameKey(int name);               /* its setting is name_<key> */
int gtNameGroup(int name);                     /* GT_NAMES_* */
int gtPartyNameFits(const char* spelling);     /* fits the menu's 72-pixel name column */
const char* gtPartyName(int member);           /* UTF-8 override for this slot, or "" to use the save */
/* Its spelling as GT_NAME_DISC, GT_NAME_ORIGINAL or GT_NAME_JAPANESE gives it (read off that release's discs):
 * "" when they are not there (or a choice that needs none: the original's on the original's own text). */
const char* gtNameSpelling(int name, int which);
/* Its label (F1): the disc's spelling, the original release's before it where it differs ("original / disc"). */
void gtNameLabel(int name, char* out, size_t size);
/* Whether a choice can be made for the running disc: GT_NAME_ORIGINAL and GT_NAME_JAPANESE need their discs. */
int gtNamesOffered(int choice);
unsigned gtNamesSpellingsId(void);             /* changes when spellings are read again (other discs found) */
int gtNameChoice(int name);                    /* GT_NAME_* */
void gtNameSetChoice(int name, int choice);    /* and settings.ini */
/* The player's own spelling (GT_NAME_CUSTOM; kept while another choice is made): "" for none. Setting it saves
 * it (at most GT_NAME_CUSTOM_MAX bytes, one line, spaces at its ends dropped) without changing the choice; a
 * custom choice with no spelling is the disc's. */
const char* gtNameCustom(int name);
void gtNameSetCustom(int name, const char* spelling);
/* One choice for every name (a preset, below GT_NAME_PRESETS); the one every name has, or -1 (each its own). */
void gtNamesSetAll(int choice);
/* The running disc's text (gametext.c sets it): GT_RELEASE_* or -1 (unsupported or none yet). */
void gtNamesSetDisc(int release);
int gtNamesDisc(void);
/* Discs came or went (gametext.c): every spelling is read again when next asked for. */
void gtNamesForget(void);
int gtNamesAll(void);
int gtNamesActive(void);                       /* a name has a choice other than the disc's */
/* A choice other than the disc's is saved (whatever discs are there): the game's text goes through the names. */
int gtNamesChosen(void);
unsigned gtNamesId(void);                      /* the choices (a text made for them is good for them again) */
void gameTextNamesChanged(void);               /* gametext.c: a choice changed */

/* Where a spelling is in a release's text: a text entry (a field's dialogue or a table, GtKey), and from the
 * start of its word `word` (words are runs of one kind of letter: Latin, katakana, hiragana, kanji) `words` whole
 * words, or (chars > 0) that many characters. Numbers only: the spelling is the disc's. */
enum { GT_SPOT_FIELD = GT_KINDS, GT_SPOT_PARTY };
typedef struct {
    uint8_t kind;   /* GT_KIND_*, GT_SPOT_FIELD, GT_SPOT_PARTY (entry = character id) */
    uint8_t disc;   /* 1 or 2 */
    uint16_t file;  /* the field, or the table's file in its kind's directory */
    uint8_t member; /* the bundle member (from 1) or 0 */
    uint16_t entry;
    uint8_t word, words, chars;
} GtSpot;
typedef struct GtNamesCodec GtNamesCodec;
/* gametext.c: the entry a spot names, on `release`'s disc (the game's codes up to its end code), and its font's
 * codec; NULL when those discs or that entry are not there. Good until gtNamesEntriesDone. */
const uint8_t* gtNamesEntry(int release, const GtSpot* spot, GtNamesCodec* codec);
void gtNamesEntriesDone(void);
/* A form's spot k (0, 1) in a release's text (NULL: none): what the tests serve their texts by. */
const GtSpot* gtNameSpot(int name, int form, int release, int k);
/* gametext.c: the running disc's text as gtNamesSetDisc has it, told it now (F1 before the game shows a text). */
int gameTextNamesRelease(void);

/* The game's codes as characters: the code point of the glyph at s (0: a glyph of no letter, a space or
 * sign), its length in *length, -1 when s is no glyph of the font; a character's code (its length, 0: the
 * font has none). */
struct GtNamesCodec {
    int (*decode)(void* ctx, const uint8_t* s, int* length);
    int (*encode)(void* ctx, unsigned codePoint, uint8_t out[3]);
    void* ctx;
};
/* `text` (the game's codes, up to its end code) with each chosen spelling in place of the other in a table of
 * `scope` (GT_SCOPE_*), into out: its length with the end code, or 0 when nothing changed (or it did not fit). */
int gtNamesApply(const uint8_t* text, unsigned scope, const GtNamesCodec* codec, uint8_t* out, int cap);
/* Whether the running game's font has every letter of a spelling (UTF-8): 1, or 0 when it lacks one or the spelling
 * is not valid UTF-8 (each text with the name keeps the disc's spelling then); -1 with no game running (nothing to
 * tell yet). */
int gameTextFontSpells(const char* spelling);

#endif
