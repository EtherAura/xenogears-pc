/* Dialogue in a second language. Keep the pictures with the line:
 * no encoded strings or glyph references go into the game's state. */
#include <SDL3/SDL_stdinc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "main/dialog.h"
#include "main/game_state.h"
#include "pc_pad.h"
#include "gametext.h"

enum { MAX_ITEMS = 4096, MAX_STEPS = 8192, MAX_DEPTH = 8 };
static SecondItem items[MAX_ITEMS];

/* Each bank lookup unpacks the kernel. Keep each table (or its absence)
 * for this call only. The bank number in the text is a byte. */
typedef struct Bank {
    struct Bank* next;
    int number;
    uint8_t* data;
    GtTable table;
} Bank;

typedef struct {
    GtImage* image;
    const GtFont *font, *base;
    Bank* banks;
    uint8_t *initial, *kernel;
    const uint8_t* codes;
    unsigned pairs;
    int triedCodes, triedNames;
} Language;

typedef struct {
    Language source, running;
    const GtPack* pack;
    const GtFont *otherFont, *otherBase;
    int disc;
    const SecondValues* values;
    int count, closed, steps, depth;
    size_t bankBytes;
} Reader;

/* Either image bytes or a pack entry. Only 0B can leave a partial code
 * in front of the next tag (up to three bytes, then at most four more). */
typedef struct {
    const uint8_t* s;
    int left;
    int rest; /* the table's bytes behind these */
    const char* text;
    uint8_t pending[8];
} Input;

static void release(Language* lang) {
    free(lang->initial);
    free(lang->kernel);
    while (lang->banks != NULL) {
        Bank* b = lang->banks;
        lang->banks = b->next;
        free(b->data);
        free(b);
    }
}

/* gtTableEntry stops at the table's end or 4096 bytes. In tables read in
 * any order, another entry can start anywhere inside this one. In ordered
 * tables no code reaches over the next higher offset; a text without an end
 * code before it goes on there, as in the game (US room 209, line 98). */
static int entry(const GtImage* image, const GtTable* table, int index, Input* in) {
    int length;
    *in = (Input){.s = gtTableEntry(table, index, &length)};
    in->left = length;
    if (in->s == NULL || gtImageJ2cChinese(image)) return in->s != NULL;
    for (int i = 0; i < table->count; i++) {
        const uint8_t* off = table->base + 4 + 2 * i;
        const uint8_t* next = table->base + (off[0] | off[1] << 8);
        if (next > in->s && next - in->s < in->left) in->left = (int)(next - in->s);
    }
    in->rest = length - in->left;
    return 1;
}

static SecondReason emit(Reader* r, SecondItem item) {
    if (r->count == MAX_ITEMS) return SECOND_BAD_CODE;
    items[r->count++] = item;
    if (item.kind == SECOND_CLOSE) r->closed = 1;
    return SECOND_OK;
}

static SecondReason emitGlyph(Reader* r, const GtFont* font, int g, unsigned character) {
    SecondItem item = {.kind = SECOND_LETTER, .character = character, .width = gtFontWide(font, g) ? 3 : 2};
    memcpy(item.rows, font->bits + g * 22, sizeof item.rows);
    return emit(r, item);
}

/* A disc with a known change of language can replace letters at retail
 * codes. An unpatched text image can still supply a comparison font. */
static const GtFont* retailFont(const GtSecondSource* src, const char* region) {
    int running = !strcmp(region, gtImageRegion(src->runningImage));
    const GtImage* image = running ? src->runningImage : src->otherImage;
    const char* language = gtImageLanguage(image);
    const char* original = !strcmp(region, "US") ? "en" : "ja";
    if (image && !strcmp(region, gtImageRegion(image)) &&
        (gtImageRelease(image) || !language || !*language || !strcmp(language, original)))
        return running ? &src->running : src->otherFont;
    if (gtImageRelease(src->textImage) && !strcmp(region, gtImageRegion(src->textImage))) return src->textFont;
    return NULL;
}

static unsigned retailCharacter(const char* region, const GtFont* font, const GtFont* base, int g) {
    if (!base || (font != base && (g >= base->count || memcmp(font->bits + g * 22, base->bits + g * 22, 22))))
        return 0;
    int count;
    const uint16_t* unicode = gtFontUnicode(region, &count);
    return unicode && g < count ? unicode[g] : 0;
}

static SecondReason letter(Reader* r, const Language* lang, const uint8_t* s, int left, int* length) {
    const GtFont* font = lang->font;
    if (*s >= font->lead && left < 2) return SECOND_BAD_LETTER; /* gtFontDecode reads the trail */
    if (s[0] == 0xFF && s[1] == 0xFF) {
        SecondItem item = {.kind = SECOND_LETTER, .character = 0x25A1, .width = 3};
        *length = 2;
        memcpy(item.rows, crossedBoxGlyph, sizeof item.rows);
        return emit(r, item);
    }
    int g = gtFontDecode(font, s, length);
    if (g < 0) return SECOND_BAD_LETTER;
    unsigned cp = retailCharacter(gtImageRegion(lang->image), font, lang->base, g);
    return emitGlyph(r, font, g, cp);
}

static SecondReason readText(Reader* r, const Language* lang, Input in);

static Bank* bankOf(Reader* r, Language* lang, int number) {
    for (Bank* b = lang->banks; b; b = b->next)
        if (b->number == number) return b;
    Bank* b = calloc(1, sizeof *b);
    if (!b) return NULL;
    b->number = number;
    b->next = lang->banks;
    lang->banks = b;
    GtKey key = {GT_KIND_KERNEL, 7, number + 1};
    int size;
    b->data = gtImageTable(lang->image, &key, &size);
    if (b->data) {
        r->bankBytes += (size_t)size;
        if (r->bankBytes > (16u << 20) || !gtImageTableParse(lang->image, b->data, size, &b->table)) return NULL;
    }
    return b;
}

/* The source has first choice for each substitution, even inside a
 * substring that had to come from the running release. */
static SecondReason readBank(Reader* r, int bank, int index) {
    Language* lang = &r->source;
    if (r->pack) {
        for (int disc = r->disc; disc >= 1; disc--) {
            char key[64];
            snprintf(key, sizeof key, "kernel/%d/%d/%d", disc, bank + 1, index);
            const char* text = gtPackFind(r->pack, key, NULL, NULL);
            if (text) return readText(r, &r->running, (Input){.text = text});
        }
        lang = &r->running;
    }
    for (;;) {
        Bank* b = bankOf(r, lang, bank);
        if (!b) return SECOND_BAD_CODE;
        Input text;
        if (entry(lang->image, &b->table, index, &text)) return readText(r, lang, text);
        if (lang->image == r->running.image) return SECOND_BAD_CODE;
        lang = &r->running;
    }
}

static SecondReason bankText(Reader* r, int bank, int index) {
    if (r->depth >= MAX_DEPTH) return SECOND_BAD_CODE;
    r->depth++;
    SecondReason why = readBank(r, bank, index);
    r->depth--;
    return why;
}

static uint32_t read32(const uint8_t* p) {
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

/* Bank 27 is different. Member 28 of the unpacked kernel is a raw array
 * of pairs, indexed by the initial names and the number formatter. */
static void loadCodes(Language* lang) {
    int bytes, size;
    uint8_t* packed = gtImageFile(lang->image, 1, 7, &bytes);
    uint8_t* data = lang->kernel = gtLzss(packed, bytes, &size);
    free(packed);
    if (data == NULL || size < 29 * 4) return;
    unsigned count = read32(data);
    if (count < 28 || count > 512 || (count + 1) * 4 > (unsigned)size) return;
    unsigned start = read32(data + 28 * 4);
    unsigned end = count == 28 ? (unsigned)size : read32(data + 29 * 4);
    if (start < (count + 1) * 4 || start >= end || end > (unsigned)size) return;
    lang->codes = data + start;
    lang->pairs = (end - start) / 2;
}

/* decodeCharacterCodes omits a leading zero. Check that a pair really
 * describes one letter in this font, including a possible zero trail. */
static int characterCode(Language* lang, unsigned code, uint8_t* out) {
    if (!lang->triedCodes) {
        lang->triedCodes = 1;
        loadCodes(lang);
    }
    if (code >= lang->pairs) return 0;
    const uint8_t* pair = lang->codes + code * 2;
    if (pair[0]) {
        if (pair[0] < lang->font->lead) return 0;
        out[0] = pair[0];
        out[1] = pair[1];
        return 2;
    }
    if (pair[1] < lang->font->first || pair[1] >= lang->font->lead) return 0;
    out[0] = pair[1];
    return 1;
}

static int defaultName(Language* lang, int member, uint8_t* out) {
    if (!lang->triedNames) {
        int size;
        lang->triedNames = 1;
        lang->initial = gtImageFile(lang->image, 0x10, 3, &size);
        if (size < (int)sizeof gameState.m0_names) {
            free(lang->initial);
            lang->initial = NULL;
        }
    }
    if (!lang->initial) return 0;
    const uint8_t* p = lang->initial + member * 0x14;
    int used = 0;
    for (int i = 0; i < 0x14; i += 2) {
        unsigned code = p[i] | p[i + 1] << 8;
        if (code == 0x0F) {
            out[used] = 0;
            return used + 1;
        }
        int n = characterCode(lang, code, out + used);
        if (!n) return 0;
        int length;
        if (n == 2 && !(out[used] == 0xFF && out[used + 1] == 0xFF) &&
            gtFontDecode(lang->font, out + used, &length) < 0) return 0;
        used += n;
    }
    return 0;
}

static SecondReason nameText(Reader* r, int member) {
    if (member >= 0x80) {
        int slot = member - 0x80;
        if (slot >= (int)sizeof gameState.m1D34_currentParty) return SECOND_BAD_CODE;
        member = gameState.m1D34_currentParty[slot];
        if (member == 0xFF) return bankText(r, 26, 0);
    }
    if (member >= 31) return SECOND_BAD_CODE;
    const uint8_t* text = gameState.m0_names[member];
    int size = sizeof gameState.m0_names[member];
    Language* lang = &r->running;
    uint8_t name[sizeof gameState.m0_names[member]];
    if (r->source.image != lang->image) {
        int n = defaultName(lang, member, name);
        /* Bytes after the end are leftovers from earlier names. A zero
         * inside a two-byte letter, on the other hand, belongs to it. */
        if (n && !memcmp(text, name, (size_t)n)) {
            int other = defaultName(&r->source, member, name);
            if (other) {
                lang = &r->source;
                size = other;
                text = name;
            }
        }
    }
    while (size > 0) {
        if (!*text) return SECOND_OK;
        int n;
        SecondReason why = letter(r, lang, text, size, &n);
        if (why != SECOND_OK) return why;
        text += n;
        size -= n;
    }
    return SECOND_BAD_CODE;
}

/* 09 and 0A print the unsigned word on pages 0 and 1. 0C prints a
 * mandatory sign and the magnitude on page 1, even for INT32_MIN. */
static SecondReason numberText(Reader* r, int kind, int index) {
    if (!r->values || index >= 4) return SECOND_BAD_CODE;
    int32_t value = r->values->m70_vars[index];
    uint32_t v = (uint32_t)value;
    unsigned base = kind == 9 ? 0 : 16;
    uint8_t text[2 * 11 + 1];
    int used = 0;
    if (kind == 0x0C) {
        if (value < 0) v = 0u - v;
        used = characterCode(&r->running, base + (value < 0 ? 10 : 11), text);
        if (!used) return SECOND_BAD_CODE;
    }
    uint32_t divisor = 1;
    while (v / divisor >= 10) divisor *= 10;
    for (; divisor; divisor /= 10) {
        int n = characterCode(&r->running, base + v / divisor % 10, text + used);
        if (!n) return SECOND_BAD_CODE;
        used += n;
    }
    text[used] = 0;
    return readText(r, &r->running, (Input){.s = text, .left = used + 1});
}

static SecondReason escape(Reader* r, const uint8_t* s) {
    extern u8 dpadButtonMapping[8];
    switch (s[1]) {
    case 0: case 1: case 0x0B: case 0x0E:
        return SECOND_OK; /* 0B leaves its operand for the next step */
    case 2: case 0x0D:
        return emit(r, (SecondItem){.kind = SECOND_CLOSE});
    case 3:
        return bankText(r, s[2], s[3]);
    case 4: {
        static const int banks[] = {22, 23, 17, 51, 50};
        if (r->values == NULL) return SECOND_BAD_CODE;
        unsigned ref = (uint16_t)r->values->m80_stringRef;
        if ((ref >> 8) >= sizeof banks / sizeof banks[0]) return SECOND_BAD_CODE;
        return bankText(r, banks[ref >> 8], ref & 0xFF);
    }
    case 5:
        return nameText(r, s[2]);
    case 6: case 7: case 8:
        return bankText(r, 23 + s[1] - 6, s[2]);
    case 9: case 0x0A: case 0x0C:
        return numberText(r, s[1], s[2]);
    case 0x0F: {
        if (s[2] >= sizeof dpadButtonMapping) return SECOND_BAD_CODE;
        int slot = pcPadDialogSlot(dpadButtonMapping[s[2]]);
        return slot < 0 ? SECOND_OK : bankText(r, 49, slot);
    }
    default: return SECOND_BAD_CODE;
    }
}

/* A pack letter goes straight to the line. Only when 0B started a code
 * that needs more bytes do we need the running font's actual code. */
static SecondReason packLetter(Reader* r, Input* in, unsigned cp, int g) {
    const uint16_t* map;
    const GtFont* own = gtPackOwnFont(r->pack, &map);
    const GtFont* font = own;
    const char* region = gtImageRegion(r->running.image);
    if (cp) {
        if (cp >= 65536) return SECOND_BAD_LETTER;
        if (own) {
            for (g = 0; g < own->count && map[g] != cp; g++) {
            }
        }
        if (!own || g == own->count) {
            font = r->running.font;
            g = gtUnicodeGlyph(region, cp, NULL);
            if ((g < 0 || g >= font->count) && r->otherFont) {
                font = r->otherFont;
                g = gtUnicodeGlyph(gameTextOtherRegion(), cp, NULL);
            }
        }
    } else if (!own) { /* <g:N> names a particular font even when it has no map entry. */
        const char* name = gtPackFontName(r->pack);
        font = !*name || !SDL_strcasecmp(name, region) ? r->running.font : r->otherFont;
    }
    if (!font || g < 0 || g >= font->count) return SECOND_BAD_LETTER;
    if (!cp) {
        if (own) cp = map[g];
        else if (font == r->otherFont) cp = retailCharacter(gameTextOtherRegion(), font, r->otherBase, g);
        else cp = retailCharacter(region, font, r->running.base, g);
    }
    if (!in->left) return emitGlyph(r, font, g, cp);
    /* A foreign glyph has no byte code here. Never invent a snapshot id. */
    if (font != r->running.font) return SECOND_BAD_CODE;
    int n = gtFontEncode(font, g, in->pending + in->left);
    if (!n) return SECOND_BAD_LETTER;
    in->left += n;
    return SECOND_OK;
}

/* Supply one more pack token. Controls, including zero operands, go
 * through the very same steps as an image's codes. */
static SecondReason nextPackToken(Reader* r, Input* in) {
    if (!in->text) return SECOND_BAD_CODE;
    if (in->left) memmove(in->pending, in->s, (size_t)in->left);
    in->s = in->pending;
    if (!*in->text) {
        in->pending[in->left++] = 0;
        in->text = NULL;
    } else if (*in->text == '\n') {
        in->pending[in->left++] = 1;
        in->text++;
    } else if (*in->text == '<') {
        GtPackTag tag;
        if (!gtPackTag(&in->text, &tag, 1)) return SECOND_BAD_CODE;
        if (!tag.length) return packLetter(r, in, tag.character, tag.glyph);
        memcpy(in->pending + in->left, tag.codes, (size_t)tag.length);
        in->left += tag.length;
    } else {
        return packLetter(r, in, gtNextUtf8(&in->text), 0);
    }
    return SECOND_OK;
}

/* Only a zero reached as a code returns from a substitution. */
static SecondReason readText(Reader* r, const Language* lang, Input in) {
    for (;;) {
        if (++r->steps > MAX_STEPS) return SECOND_BAD_CODE; /* even a bank can expand to no letters */
        int n = 1;
        SecondReason why;
        if (!in.left && in.rest) {
            in.left = in.rest;
            in.rest = 0;
        }
        if (!in.left) {
            why = nextPackToken(r, &in);
            if (why != SECOND_OK) return why;
            if (!in.left) continue; /* already emitted a pack letter */
        }
        int c = *in.s;
        if (!c) return SECOND_OK;
        if (c == 1) {
            why = emit(r, (SecondItem){.kind = SECOND_NEWLINE});
        } else if (c == 2) {
            if (in.left == 1 && in.rest && in.s[1] == 1) { /* its new line stands behind the next offset */
                in.left += in.rest;
                in.rest = 0;
            }
            if (in.left > 1 && in.s[1] == 1) n++;
            else if (in.left == 1 && in.text && *in.text == '\n') in.text++; /* <x6d 2> */
            why = emit(r, (SecondItem){.kind = SECOND_WAIT});
        } else if (c == 3) {
            why = emit(r, (SecondItem){.kind = SECOND_CLOSE});
        } else if (c == 0x0F) {
            while (in.left < 2 || in.left < gtEscapeLength(in.s[1])) {
                why = nextPackToken(r, &in);
                if (why != SECOND_OK) return why;
            }
            n = gtEscapeLength(in.s[1]);
            if (!n) return SECOND_BAD_CODE;
            why = escape(r, in.s);
        } else if (c < 0x10) {
            return SECOND_BAD_CODE;
        } else {
            if (c >= lang->font->lead && in.left == 1 && in.text) {
                why = nextPackToken(r, &in);
                if (why != SECOND_OK) return why;
            }
            why = letter(r, lang, in.s, in.left, &n);
        }
        if (why != SECOND_OK || r->closed) return why;
        in.s += n;
        in.left -= n;
    }
}

static int hasInk(int count) {
    int first, last;
    for (int i = 0; i < count; i++) {
        if (items[i].kind == SECOND_LETTER && gtGlyphInk(items[i].rows, &first, &last)) return 1;
    }
    return 0;
}

static int secondLine(const char* source, int disc, int room, int table, int line, const SecondValues* values,
                      SecondLine* out) {
    if (out == NULL) return 0;
    *out = (SecondLine){0};
    GtSecondSource src;
    out->reason = gtSecondSource(source, disc, room, table, line, &src);
    if (out->reason != SECOND_OK) return 0;
    const char* region = gtImageRegion(src.runningImage);
    const GtFont* runningBase = retailFont(&src, region);
    const GtFont* otherBase = retailFont(&src, gameTextOtherRegion());
    Reader r = {.source = {.image = src.image, .font = src.font,
                           .base = !strcmp(gtImageRegion(src.image), region) ? runningBase : otherBase},
                .running = {.image = src.runningImage, .font = &src.running, .base = runningBase},
                .pack = src.pack, .otherFont = src.otherFont, .otherBase = otherBase,
                .disc = gtImageDisc(src.runningImage), .values = values};
    if (src.pack) {
        out->reason = src.packText ? readText(&r, &r.running, (Input){.text = src.packText}) : SECOND_NO_LINE;
    } else {
        Input text;
        out->reason = entry(src.image, &src.table, line, &text) ? readText(&r, &r.source, text) : SECOND_NO_LINE;
    }
    release(&r.source);
    release(&r.running);
    free(src.owned);
    if (out->reason == SECOND_OK && table != SECOND_ROOM && !hasInk(r.count)) out->reason = SECOND_NO_LINE;
    if (out->reason != SECOND_OK) return 0;
    const char* lang = src.pack ? gtPackLanguage(src.pack) : gtImageLanguage(src.image);
    out->unspaced = lang && *lang ? !SDL_strncasecmp(lang, "ja", 2) || !SDL_strncasecmp(lang, "zh", 2)
                                 : !strcmp(gtImageRegion(src.image), "JP");
    out->items = items;
    out->count = r.count;
    return 1;
}

int gameTextSecondLine(const char* source, int disc, int room, int line, const SecondValues* values, SecondLine* out) {
    return secondLine(source, disc, room, SECOND_ROOM, line, values, out);
}

int gameTextSecondTable(const char* source, int table, int line, const SecondValues* values, SecondLine* out) {
    return secondLine(source, gtCurrentDisc(), -1, table, line, values, out);
}
