/*
 * Names as the player wants them spelt (gametext.h "names"; xg-1p6wc).
 *
 * A fan retranslation renames some of the original English release's people,
 * places and terms (Krelian is Karellen, Aveh is Av...). Per name the player
 * keeps the disc's spelling, or has the original release's or the
 * retranslation's wherever the game's text has the other, whatever the disc.
 *
 * The pairs are facts, gathered by comparing the release's text
 * with Perfect Works 0.12.1's (every table and field, exported from the
 * player's own images; the table pairs by entry, the dialogue by the field
 * entry both texts have the name in). Left out: names the retranslation spells
 * one way here and another there (Heimdal, Brigandier), the release's own
 * misspellings of a name it mostly spells as the retranslation does (Kahn for
 * Khan), and ability names the rebalance replaced.
 *
 * A spelling is matched as a word: not after a letter, and before no letter
 * but a capital (the squeezed names of a menu: MerkabahMap) or a plural s;
 * in capitals too where it has CAPS_MIN letters or more (NORTUNE). The
 * longest spelling at a place wins (Anima Relic before Relic, Carlin before
 * Carl). A form of an ordinary word changes back only where it is the name:
 * a speaker's label (Rank, a new line, its quote), not Rank A prisoners
 * (ONEWAY: the original's spelling becomes the retranslation's, never back).
 * A new line in a spelling (\n) is the printer's (01).
 *
 * Measured on the two texts (each name chosen the other way,):
 * see docs/PERFECT_WORKS.md "Names".
 */

#include <stdio.h>
#include <string.h>

#include "gametext.h"
#include "settings.h"

#define NOT_WORLD (GT_SCOPE_FIELD | GT_SCOPE_BATTLE | GT_SCOPE_MENUS | GT_SCOPE_NAMES)
#define ONEWAY 0x100 /* only the original's spelling becomes the retranslation's */
#define CAPS_MIN 3   /* a spelling this long matches in capitals too (NORTUNE) */

typedef struct {
    const char *original, *retranslation; /* the first form's are the name's spellings (F1) */
    unsigned flags;                       /* GT_SCOPE_* (0: every table), ONEWAY */
} Form;

typedef struct {
    const char* key;
    int group;
    Form forms[4];
} Term;

static const Term terms[] = {
    /* people */
    {"krelian", GT_NAMES_PEOPLE, {{"Krelian", "Karellen", 0}, {"Krel", "Karel", 0}}},
    {"miang", GT_NAMES_PEOPLE, {{"Miang", "Myyah", 0}}},
    {"kahr", GT_NAMES_PEOPLE, {{"Kahr", "Carl", 0}, {"Kahran", "Carlin", 0}}},
    {"elhaym", GT_NAMES_PEOPLE, {{"Elhaym", "Elehayym", 0}}},
    {"jessie", GT_NAMES_PEOPLE, {{"Jessie", "Jesse", 0}}},
    {"maison", GT_NAMES_PEOPLE, {{"Maison", "Mason", 0}}},
    {"alice", GT_NAMES_PEOPLE, {{"Alice", "Arle", 0}}},
    {"vanderkaum", GT_NAMES_PEOPLE, {{"Vanderkaum", "Vanderkam", 0}}},
    {"kelvena", GT_NAMES_PEOPLE, {{"Kelvena", "Cherubina", 0}, {"Kelvina", "Cherubina", ONEWAY}}},
    {"tolone", GT_NAMES_PEOPLE, {{"Tolone", "Throne", 0}}},
    {"razael", GT_NAMES_PEOPLE, {{"Razael", "Raziel", 0}}},
    {"medena", GT_NAMES_PEOPLE, {{"Medena", "Medina", 0}}},
    {"suzarn", GT_NAMES_PEOPLE, {{"Suzarn", "Suzanne", 0}}},
    {"helmholz", GT_NAMES_PEOPLE, {{"Helmholz", "Helmholtz", 0}}},
    {"stratski", GT_NAMES_PEOPLE, {{"Stratski", "Strachey", 0}}},
    {"jerico", GT_NAMES_PEOPLE, {{"Jerico", "Jellicoe", 0}}},
    {"broyer", GT_NAMES_PEOPLE, {{"Broyer", "Breuer", 0}}},
    {"taura", GT_NAMES_PEOPLE, {{"Taura", "Torah", 0}}},
    {"martle", GT_NAMES_PEOPLE, {{"Martle", "Myrtle", 0}}},
    {"falkon", GT_NAMES_PEOPLE, {{"Falkon", "Falke", 0}}},
    {"farrant", GT_NAMES_PEOPLE, {{"Farrant", "Vorland", 0}}},
    /* Rank and Wind are ordinary words in the retranslation's text: back only as a speaker's label (the name, a
     * new line, the quote) */
    {"renk", GT_NAMES_PEOPLE, {{"Renk", "Rank", ONEWAY}, {"Renk\n\"", "Rank\n\"", 0}}},
    {"vind", GT_NAMES_PEOPLE, {{"Vind", "Wind", ONEWAY}, {"Vind\n\"", "Wind\n\"", 0}}},
    /* places */
    {"aveh", GT_NAMES_PLACES, {{"Aveh", "Av", 0}}},
    {"bledavik", GT_NAMES_PLACES, {{"Bledavik", "Breidablik", 0}}},
    {"thames", GT_NAMES_PLACES, {{"Thames", "Tamuz", 0}}},
    {"nortune", GT_NAMES_PLACES, {{"Nortune", "Noatun", 0}, {"Nortuna", "Noatuna", 0}}},
    {"ignas", GT_NAMES_PLACES, {{"Ignas", "Ignis", 0}}},
    {"etrenank", GT_NAMES_PLACES, {{"Etrenank", "Etemenanki", 0}}},
    {"merkava", GT_NAMES_PLACES, {{"Merkava", "Merkabah", 0}}},
    {"mahanon", GT_NAMES_PLACES, {{"Mahanon", "Machanon", 0}}},
    {"aquvy", GT_NAMES_PLACES, {{"Aquvy", "Aqvi", 0}}},
    {"golgoda", GT_NAMES_PLACES, {{"Golgoda", "Golgotha", 0}}},
    {"elru", GT_NAMES_PLACES, {{"Elru", "Elul", 0}}},
    {"kadomony", GT_NAMES_PLACES, {{"Kadomony", "Kadmoni", 0}}},
    {"yamoto", GT_NAMES_PLACES, {{"Yamoto", "Yamato", 0}}},
    /* groups and terms */
    {"ethos", GT_NAMES_TERMS, {{"Ethos", "Church", 0}}},
    {"gebler", GT_NAMES_TERMS, {{"Gebler", "Geburah", 0}}},
    {"wels", GT_NAMES_TERMS, {{"Wels", "Verus", 0}}},
    /* the world map's place names say Anima Dungeon where the dialogue says Vessel of Anima */
    {"relic",
     GT_NAMES_TERMS,
     {{"Relic", "Vessel", NOT_WORLD},
      {"Anima Relic", "Vessel of Anima", NOT_WORLD},
      {"Anima Relics", "Vessels of Anima", NOT_WORLD},
      {"Anima Relic", "Anima Dungeon", GT_SCOPE_WORLD}}},
    {"seraph", GT_NAMES_TERMS, {{"Seraph", "Aeon", 0}}},
    {"kahal", GT_NAMES_TERMS, {{"Kahal", "Qahal", 0}}},
    {"gaetia", GT_NAMES_TERMS, {{"Gaetia", "Goetia", 0}}},
    {"anonelbe", GT_NAMES_TERMS, {{"Anonelbe", "Ahnenerbe", 0}}},
    /* Gears and monsters */
    {"seibzehn", GT_NAMES_GEARS, {{"Seibzehn", "Siebzehn", 0}}},
    {"alkanshel", GT_NAMES_GEARS, {{"Alkanshel", "Arc-en-Ciel", 0}}},
    {"schpariel", GT_NAMES_GEARS, {{"Schpariel", "Spirale", 0}}},
    {"gungany", GT_NAMES_GEARS, {{"Gungany", "Gungnir", 0}}},
    {"sufal", GT_NAMES_GEARS, {{"Sufal", "Sphar", 0}}},
    {"urobolus", GT_NAMES_GEARS, {{"Urobolus", "Ouroboros", 0}}},
    {"amphysvena", GT_NAMES_GEARS, {{"Amphysvena", "Amphisbaena", 0}}},
    {"opiomorph", GT_NAMES_GEARS, {{"Opiomorph", "Ophiomorphous", 0}}},
    {"metaron", GT_NAMES_GEARS, {{"Metaron", "Metatron", 0}}},
    {"sundel", GT_NAMES_GEARS, {{"Sundel", "Sandalphon", 0}}},
    {"harlute", GT_NAMES_GEARS, {{"Harlute", "Harut", 0}}},
    {"marlute", GT_NAMES_GEARS, {{"Marlute", "Marut", 0}}},
    {"skyghene", GT_NAMES_GEARS, {{"Skyghene", "Skyscreech", 0}}},
    {"picotiles", GT_NAMES_GEARS, {{"Picotiles", "Picotiels", 0}}},
};
#define TERMS ((int)(sizeof(terms) / sizeof(terms[0])))
#define FORMS 4

/* ---- the choices ------------------------------------------------------------------------------ */

static int choices[TERMS]; /* GT_NAME_* */
static int loaded, active;

static void settingKey(int name, char* out, size_t size) { snprintf(out, size, "name_%s", terms[name].key); }

static void load(void) {
    if (loaded) return;
    loaded = 1;
    active = 0;
    for (int i = 0; i < TERMS; i++) {
        char key[40], comment[160];
        settingKey(i, key, sizeof key);
        snprintf(comment, sizeof comment, "%s: 0 as the disc spells it (default), 1 %s, 2 %s", key,
                 terms[i].forms[0].original, terms[i].forms[0].retranslation);
        settingsDescribe(key, comment);
        int v = settingsInt(key, GT_NAME_DISC);
        choices[i] = v == GT_NAME_ORIGINAL || v == GT_NAME_RETRANSLATION ? v : GT_NAME_DISC;
        active |= choices[i] != GT_NAME_DISC;
    }
}

int gtNamesCount(void) { return TERMS; }
const char* gtNameKey(int name) { return name >= 0 && name < TERMS ? terms[name].key : ""; }
int gtNameGroup(int name) { return name >= 0 && name < TERMS ? terms[name].group : 0; }

const char* gtNameSpelling(int name, int which) {
    if (name < 0 || name >= TERMS) return "";
    return which == GT_NAME_RETRANSLATION ? terms[name].forms[0].retranslation : terms[name].forms[0].original;
}

int gtNameChoice(int name) {
    load();
    return name >= 0 && name < TERMS ? choices[name] : GT_NAME_DISC;
}

static void setChoice(int name, int choice) {
    char key[40];
    choices[name] = choice;
    settingKey(name, key, sizeof key);
    if (choice == GT_NAME_DISC) settingsUnset(key);
    else settingsSetInt(key, choice);
}

static void changed(void) {
    active = 0;
    for (int i = 0; i < TERMS; i++) active |= choices[i] != GT_NAME_DISC;
    settingsSave();
    gameTextNamesChanged();
}

void gtNameSetChoice(int name, int choice) {
    load();
    if (name < 0 || name >= TERMS || choice < 0 || choice >= GT_NAME_CHOICES || choices[name] == choice) return;
    setChoice(name, choice);
    changed();
}

void gtNamesSetAll(int choice) {
    load();
    if (choice < 0 || choice >= GT_NAME_CHOICES) return;
    for (int i = 0; i < TERMS; i++) setChoice(i, choice);
    changed();
}

int gtNamesAll(void) {
    load();
    for (int i = 1; i < TERMS; i++) {
        if (choices[i] != choices[0]) return -1;
    }
    return choices[0];
}

int gtNamesActive(void) {
    load();
    return active;
}

unsigned gtNamesId(void) {
    load();
    unsigned h = 2166136261u;
    for (int i = 0; i < TERMS; i++) h = (h ^ (unsigned)choices[i]) * 16777619u;
    return h;
}

/* ---- the text --------------------------------------------------------------------------------- */

static int isUpper(unsigned c) { return (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7); }
static int isLower(unsigned c) { return (c >= 'a' && c <= 'z') || (c >= 0xDF && c <= 0xFF && c != 0xF7); }
static int isLetter(unsigned c) {
    return isUpper(c) || isLower(c) || (c >= 0x100 && c <= 0x24F) || (c >= 0x370 && c <= 0x52F);
}
static unsigned upper(unsigned c) { return (c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7) ? c - 32 : c; }

#define TOKENS 2048
typedef struct {
    int cp[TOKENS + 2]; /* the character (0: none: a control code, a glyph of no character), two past the end */
    int at[TOKENS + 1]; /* where it starts in the text; at[count]: the end code */
    int count;
} Tokens;

/* A text's characters as the font says, up to its end code: 0 when it holds a glyph the font does not know. */
static int tokenize(const uint8_t* s, const GtNamesCodec* codec, Tokens* t) {
    static const int8_t escape[16] = {3, 3, 3, 4, 2, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3};
    int at = 0;
    t->count = 0;
    while (s[at] != 0) {
        if (t->count == TOKENS) return 0;
        int c = s[at], length = 1, cp = 0;
        if (c == 0x0F) length = escape[s[at + 1] & 15];
        else if (c == 0x01) cp = '\n';
        else if (c < 0x10) length = 1;
        else if (c == 0xFF && s[at + 1] == 0xFF) length = 2;               /* the crossed box */
        else if (c == 0xFF && s[at + 1] >= 0xC0 && s[at + 1] < 0xFF) length = 3; /* a glyph a source brought */
        else if ((cp = codec->decode(codec->ctx, s + at, &length)) < 0 || length < 1) return 0;
        t->cp[t->count] = cp;
        t->at[t->count++] = at;
        at += length;
    }
    t->at[t->count] = at;
    t->cp[t->count] = t->cp[t->count + 1] = 0;
    return 1;
}

static int utf8(const char** p) {
    const unsigned char* s = (const unsigned char*)*p;
    int c = s[0], n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    if (n == 2) c = (c & 0x1F) << 6 | (s[1] & 0x3F);
    else if (n == 3) c = (c & 0x0F) << 12 | (s[1] & 0x3F) << 6 | (s[2] & 0x3F);
    else if (n == 4) c = (c & 0x07) << 18 | (s[1] & 0x3F) << 12 | (s[2] & 0x3F) << 6 | (s[3] & 0x3F);
    *p += n;
    return c;
}

/* How many tokens from i the spelling takes (its own capitals: caps), or 0. */
static int match(const Tokens* t, int i, const char* spelling, int caps) {
    int n = 0;
    unsigned last = 0;
    for (const char* p = spelling; *p;) {
        unsigned want = (unsigned)utf8(&p);
        if (caps) want = upper(want);
        if (i + n >= t->count || (unsigned)t->cp[i + n] != want) return 0;
        last = want;
        n++;
    }
    if (isLetter(last)) {
        unsigned next = (unsigned)t->cp[i + n], after = (unsigned)t->cp[i + n + 1];
        int plural = next == (caps ? 'S' : 's') && !isLetter(after);
        if (isLetter(next) && !plural && (caps || !isUpper(next))) return 0;
    }
    return n;
}

static int put(uint8_t* out, int* used, int cap, const uint8_t* bytes, int n) {
    if (*used + n > cap) return 0;
    memcpy(out + *used, bytes, (size_t)n);
    *used += n;
    return 1;
}

int gtNamesApply(const uint8_t* text, unsigned scope, const GtNamesCodec* codec, uint8_t* out, int cap) {
    static Tokens t;
    if (!gtNamesActive() || text == NULL || codec == NULL || !tokenize(text, codec, &t)) return 0;
    int used = 0, changes = 0;
    for (int i = 0; i < t.count;) {
        const char* to = NULL;
        int best = 0, bestCaps = 0;
        if (isLetter((unsigned)t.cp[i]) && (i == 0 || !isLetter((unsigned)t.cp[i - 1]))) {
            for (int k = 0; k < TERMS; k++) {
                if (choices[k] == GT_NAME_DISC) continue;
                int toOriginal = choices[k] == GT_NAME_ORIGINAL;
                for (int f = 0; f < FORMS && terms[k].forms[f].original != NULL; f++) {
                    const Form* form = &terms[k].forms[f];
                    if ((form->flags & 0xFF) != 0 && !(form->flags & scope)) continue;
                    if (toOriginal && (form->flags & ONEWAY)) continue;
                    const char* from = toOriginal ? form->retranslation : form->original;
                    for (int caps = 0; caps < 2; caps++) {
                        if (caps && strlen(from) < CAPS_MIN) break;
                        int n = match(&t, i, from, caps);
                        if (n > best) {
                            best = n;
                            bestCaps = caps;
                            to = toOriginal ? form->original : form->retranslation;
                        }
                    }
                }
            }
        }
        if (best == 0) {
            if (!put(out, &used, cap, text + t.at[i], t.at[i + 1] - t.at[i])) return 0;
            i++;
            continue;
        }
        for (const char* p = to; *p;) {
            unsigned c = (unsigned)utf8(&p);
            uint8_t code[3] = {0x01};
            int n = c == '\n' ? 1 : codec->encode(codec->ctx, bestCaps ? upper(c) : c, code);
            if (n <= 0) return 0; /* the font has no such letter: the disc's text */
            if (!put(out, &used, cap, code, n)) return 0;
        }
        changes++;
        i += best;
    }
    static const uint8_t end = 0;
    if (changes == 0 || !put(out, &used, cap, &end, 1)) return 0;
    return used;
}
