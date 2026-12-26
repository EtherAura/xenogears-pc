/* Names as the player spells them (system/gametext_names.c): spellings read at the table's spots (agreeing, or
 * none; a release's discs not there, its choices none), round trips, word edges, capitals, the longest spelling,
 * the tables a spelling is changed in, one-way spellings, the game's codes kept, the presets and the settings.
 * The spellings are made up here (none a disc's), served as the texts the spots name; a synthetic font (ASCII, the
 * game's control codes below 0x10, a byte of its own for each other character); no disc, GPU or window. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system/gametext.h"

static int checks, failures, changes;
static char why[600];
#define CHECK_DETAIL why
#include "test/check.h"

void gameTextNamesChanged(void) { changes++; }

/* ---- the synthetic font ----------------------------------------------------------------------------------- */

static unsigned others[127]; /* the characters past ASCII, each a byte of its own: 0x80 + its place here */
static int otherCount;
static int lacking;          /* a character the font has no glyph for (0: none) */
static int japanese = 1;     /* the font has the Japanese letters (0: none, a Japanese name cannot be written) */

static int byteOf(unsigned cp) {
    for (int i = 0; i < otherCount; i++) {
        if (others[i] == cp) return 0x80 + i;
    }
    if (otherCount == (int)(sizeof others / sizeof others[0])) return -1;
    others[otherCount] = cp;
    return 0x80 + otherCount++;
}

static int decode(void* ctx, const uint8_t* s, int* length) {
    (void)ctx;
    *length = 1;
    if (s[0] == 0xFF && s[1] == 0xC0) { /* a borrowed glyph: the third byte names its picture here */
        *length = 3;
        s += 2;
    }
    if (s[0] >= 0x80) return s[0] - 0x80 < otherCount ? (int)others[s[0] - 0x80] : -1;
    return s[0] >= 0x20 ? s[0] : 0;
}

static int encode(void* ctx, unsigned cp, uint8_t out[3]) {
    (void)ctx;
    if ((int)cp == lacking) return 0;
    if (cp >= 0x80) {
        int b = cp >= 0x3000 && !japanese ? -1 : byteOf(cp);
        if (b < 0) return 0;
        out[0] = (uint8_t)b;
        return 1;
    }
    if (cp < 0x20 || cp == 0x7F) return 0;
    out[0] = (uint8_t)cp;
    return 1;
}

static const GtNamesCodec codec = {decode, encode, NULL};

/* A text (UTF-8, the game's control codes as they are) as the synthetic font codes it. */
static const char* coded(const char* utf8) {
    static char out[1024];
    int n = 0;
    for (const unsigned char* p = (const unsigned char*)utf8; *p && n < (int)sizeof out - 1;) {
        unsigned c = *p;
        int len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        if (len == 2) c = (c & 0x1F) << 6 | (p[1] & 0x3F);
        else if (len == 3) c = (c & 0x0F) << 12 | (p[1] & 0x3F) << 6 | (p[2] & 0x3F);
        out[n++] = (char)(c < 0x80 ? (int)c : byteOf(c));
        p += len;
    }
    out[n] = 0;
    return out;
}

/* ---- the made-up spellings, served at the spots --------------------------------------------------------------- */

/* The names the cases below use, each release's spelling per form (the US release's, the retranslated disc's, the
 * Japanese release's); the others' are made from their place and their spots' shapes. A form's spellings have as
 * many words as its spots take. */
typedef struct {
    const char* key;
    const char* s[GT_RELEASES][4];
} Fake;
static const Fake fakes[] = {
    {"krelian", {{"Kriel", "Krie"}, {"Kariel", "Karie"}, {"カリエル", "カリエ"}}},
    {"aveh", {{"Ovah"}, {"Ov"}, {"オヴァ"}}},
    {"merkava", {{"Merkova"}, {"Merkoboh"}, {"メルコバ"}}},
    {"kahr", {{"Kohr", "Kohran"}, {"Corl", "Corlin"}, {"コール", "コーラン"}}},
    {"relic",
     {{"Relik", "Anima Relik", "Anima Reliks", "Anima Relik"},
      {"Vesel", "Vesel of Anima", "Vesels of Anima", "Anima Dungen"},
      {"箱", "アニマの箱", "アニマの箱", "アニマの箱ダン"}}},
    {"renk", {{"Ronk"}, {"Rook"}, {"ロンク"}}},
    {"vind", {{"Vond"}, {"Wand"}, {"ヴォンド"}}},
    {"kelvena", {{"Kelvana", "Kelvani"}, {"Cherubana", "Cherubana"}, {"ケルバナ", "ケルバナ"}}},
    {"nortune", {{"Nortane", "Nortana"}, {"Noatan", "Noatana"}, {"ノアタン", "ノアタン"}}},
    {"wels", {{"Wols"}, {"Verua"}, {"ウォルス"}}},
    {"ethos", {{"Ethas"}, {"Chorch"}, {"礼拝"}}},
};

static int discs[GT_RELEASES] = {1, 1, 1}; /* each release's discs there */
static int disagreeName = -1, disagreeRelease = -1; /* its second spot another text's */

static void putCp(char* out, int* n, unsigned c) {
    if (c < 0x80) out[(*n)++] = (char)c;
    else if (c < 0x800) out[(*n)++] = (char)(0xC0 | c >> 6), out[(*n)++] = (char)(0x80 | (c & 63));
    else out[(*n)++] = (char)(0xE0 | c >> 12), out[(*n)++] = (char)(0x80 | ((c >> 6) & 63)), out[(*n)++] = (char)(0x80 | (c & 63));
    out[*n] = 0;
}

/* A made-up spelling of the shape a spot takes: its words (Latin ones; Japanese ones katakana and hiragana by
 * turns), or its characters (katakana). */
static const char* madeUp(int name, int form, int release, const GtSpot* spot) {
    static char out[96];
    int n = 0;
    out[0] = 0;
    if (spot->chars > 0) {
        for (int i = 0; i < spot->chars; i++) putCp(out, &n, i == 0 ? 0x30B8 : i == 1 ? 0x30A2 + name % 40 : 0x30F3);
        return out;
    }
    for (int w = 0; w < spot->words; w++) {
        if (release == GT_RELEASE_JP) {
            if (w % 2) putCp(out, &n, 0x306E); /* の */
            else putCp(out, &n, 0x30B8), putCp(out, &n, 0x30A2 + name % 40), putCp(out, &n, 0x30A2 + form + w);
        } else {
            n += snprintf(out + n, sizeof out - (size_t)n, "%s%s%c%c%c", w ? " " : "", w ? "x" : release ? "Rg" : "Ug",
                          'a' + name / 26, 'a' + name % 26, 'a' + form);
        }
    }
    return out;
}

static int words(const char* utf8) {
    int count = 0, last = 0;
    for (const unsigned char* p = (const unsigned char*)utf8; *p;) {
        unsigned c = *p;
        int len = c < 0x80 ? 1 : c < 0xE0 ? 2 : 3;
        if (len == 3) c = (c & 0x0F) << 12 | (p[1] & 0x3F) << 6 | (p[2] & 0x3F);
        int kind = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')  ? 1
                   : (c >= 0x30A1 && c <= 0x30FA) || c == 0x30FC ? 2
                   : c >= 0x3041 && c <= 0x3096                  ? 3
                   : c >= 0x4E00 && c <= 0x9FFF                  ? 4
                                                                 : 0;
        if (kind && kind != last) count++;
        last = kind;
        p += len;
    }
    return count;
}

static struct {
    const GtSpot* spot;
    int name, form, release, k;
} spots[2048];
static int spotCount;

static const char* fakeOf(int name, int form, int release, const GtSpot* spot) {
    for (int i = 0; i < (int)(sizeof fakes / sizeof fakes[0]); i++) {
        if (!strcmp(fakes[i].key, gtNameKey(name)) && fakes[i].s[release][form] != NULL) return fakes[i].s[release][form];
    }
    return madeUp(name, form, release, spot);
}

const uint8_t* gtNamesEntry(int release, const GtSpot* spot, GtNamesCodec* out) {
    static char text[512];
    if (!discs[release]) return NULL;
    for (int i = 0; i < spotCount; i++) {
        if (spots[i].spot != spot) continue;
        const char* spelling = fakeOf(spots[i].name, spots[i].form, release, spot);
        if (spots[i].k == 1 && spots[i].name == disagreeName && release == disagreeRelease) spelling = "Other";
        /* the spot's word after as many words of its own ("w"), a longer word for a spot of characters */
        char plain[400];
        int n = 0;
        for (int w = 0; w < spot->word; w++) n += snprintf(plain + n, sizeof plain - (size_t)n, "w ");
        if (spot->kind == GT_SPOT_PARTY) snprintf(plain, sizeof plain, "%s", spelling);
        else snprintf(plain + n, sizeof plain - (size_t)n, "%s%s, the end.", spelling, spot->chars ? "ミサ" : "");
        snprintf(text, sizeof text, "%s", coded(plain));
        *out = codec;
        return (const uint8_t*)text;
    }
    return NULL;
}

void gtNamesEntriesDone(void) {}

/* ---- the cases ----------------------------------------------------------------------------------------------- */

static int named(const char* key) {
    for (int i = 0; i < gtNamesCount(); i++) {
        if (!strcmp(gtNameKey(i), key)) return i;
    }
    fprintf(stderr, "no name %s\n", key);
    exit(2);
}

/* `text` (UTF-8, its letters coded) in a table of `scope`: the text the game is given. */
static const char* apply(const char* text, unsigned scope) {
    static char in[1024], out[4096];
    snprintf(in, sizeof in, "%s", coded(text));
    int n = gtNamesApply((const uint8_t*)in, scope, &codec, (uint8_t*)out, sizeof out);
    if (n == 0) return in;
    if (out[n - 1] != 0) return "(no end code)";
    return out;
}

static int same(const char* text, unsigned scope, const char* want) {
    char wanted[1024];
    snprintf(wanted, sizeof wanted, "%s", coded(want));
    const char* got = apply(text, scope);
    snprintf(why, sizeof why, "\"%s\" gave \"%s\", not \"%s\"", text, got, want);
    return !strcmp(got, wanted);
}

#define ALL (GT_SCOPE_FIELD | GT_SCOPE_WORLD | GT_SCOPE_BATTLE | GT_SCOPE_MENUS | GT_SCOPE_NAMES)

/* Every spot of the table: where it is, its spelling's shape the spot's. */
static int table(void) {
    int n = gtNamesCount();
    CHECK(n > 40);
    for (int i = 0; i < n; i++) {
        for (int f = 0; f < 4; f++) {
            for (int r = 0; r < GT_RELEASES; r++) {
                for (int k = 0; k < 2; k++) {
                    const GtSpot* s = gtNameSpot(i, f, r, k);
                    if (s == NULL) continue;
                    snprintf(why, sizeof why, "%s form %d release %d spot %d", gtNameKey(i), f, r, k);
                    CHECK(spotCount < (int)(sizeof spots / sizeof spots[0]));
                    CHECK(s->disc >= 1 && s->disc <= 2 && s->kind <= GT_SPOT_PARTY && (s->words >= 1 || s->chars > 0));
                    const char* fake = fakeOf(i, f, r, s);
                    CHECK(s->chars > 0 || words(fake) == s->words);
                    spots[spotCount].spot = s;
                    spots[spotCount].name = i, spots[spotCount].form = f, spots[spotCount].release = r;
                    spots[spotCount++].k = k;
                }
            }
        }
        snprintf(why, sizeof why, "name %d %s: a spot for each release's spelling", i, gtNameKey(i));
        for (int r = 0; r < GT_RELEASES; r++) CHECK(gtNameSpot(i, 0, r, 0) != NULL);
        CHECK(gtNameGroup(i) >= 0 && gtNameGroup(i) < GT_NAMES_GROUPS);
    }
    return 0;
}

/* The spellings as read: each release's, and the labels. */
static int spellings(void) {
    gtNamesSetDisc(GT_RELEASE_RETRANSLATED);
    for (int i = 0; i < gtNamesCount(); i++) {
        const char *d = gtNameSpelling(i, GT_NAME_DISC), *o = gtNameSpelling(i, GT_NAME_ORIGINAL),
                   *j = gtNameSpelling(i, GT_NAME_JAPANESE);
        snprintf(why, sizeof why, "name %s: disc \"%s\", original \"%s\", Japanese \"%s\"", gtNameKey(i), d, o, j);
        CHECK(d[0] && o[0] && j[0] && strcmp(d, o) != 0);
        CHECK(!strcmp(d, fakeOf(i, 0, GT_RELEASE_RETRANSLATED, gtNameSpot(i, 0, GT_RELEASE_RETRANSLATED, 0))));
        for (int k = 0; k < i; k++) {
            snprintf(why, sizeof why, "names %s and %s", gtNameKey(i), gtNameKey(k));
            CHECK(strcmp(gtNameKey(i), gtNameKey(k)) != 0 && strcmp(d, gtNameSpelling(k, GT_NAME_DISC)) != 0);
        }
    }
    char label[96];
    gtNameLabel(named("krelian"), label, sizeof label);
    snprintf(why, sizeof why, "label \"%s\"", label);
    CHECK(!strcmp(label, "Kriel / Kariel"));
    CHECK(!strcmp(gtNameSpelling(named("gungany"), GT_NAME_JAPANESE), madeUp(named("gungany"), 0, GT_RELEASE_JP,
                                                                                gtNameSpot(named("gungany"), 0, GT_RELEASE_JP, 0))));
    CHECK(gtNamesOffered(GT_NAME_ORIGINAL) && gtNamesOffered(GT_NAME_JAPANESE) && gtNamesOffered(GT_NAME_CUSTOM));
    return 0;
}

/* Every name's own spellings, each way, in dialogue: nothing else's spelling takes them. */
static int roundTrips(void) {
    char text[200], want[200];
    gtNamesSetAll(GT_NAME_ORIGINAL);
    for (int i = 0; i < gtNamesCount(); i++) {
        snprintf(text, sizeof text, "Hm, %s's here.", gtNameSpelling(i, GT_NAME_DISC));
        snprintf(want, sizeof want, "Hm, %s's here.", gtNameSpelling(i, GT_NAME_ORIGINAL));
        /* a spelling that is an ordinary word stays (Rook A prisoners): only its label changes back */
        if (!strcmp(gtNameKey(i), "renk") || !strcmp(gtNameKey(i), "vind")) strcpy(want, text);
        CHECK(same(text, GT_SCOPE_FIELD, want));
    }
    /* the retranslation's spellings are no choice (earlier releases offered them): the disc's, every name */
    gtNamesSetAll(GT_NAME_RETRANSLATION);
    CHECK(!gtNamesActive());
    for (int i = 0; i < gtNamesCount(); i++) {
        snprintf(text, sizeof text, "Hm, %s's here.", gtNameSpelling(i, GT_NAME_ORIGINAL));
        CHECK(same(text, GT_SCOPE_FIELD, text));
    }
    return 0;
}

static int edges(void) {
    gtNamesSetAll(GT_NAME_DISC);
    CHECK(!gtNamesActive());
    CHECK(same("Kariel said", GT_SCOPE_FIELD, "Kariel said")); /* the disc's spelling: nothing changes */
    gtNameSetChoice(named("krelian"), GT_NAME_ORIGINAL);
    CHECK(gtNamesActive());
    CHECK(same("Kariel said", GT_SCOPE_FIELD, "Kriel said"));
    CHECK(same("\"Kariel...?\"", GT_SCOPE_FIELD, "\"Kriel...?\""));
    CHECK(same("two Kariels", GT_SCOPE_FIELD, "two Kriels"));      /* a plural s */
    CHECK(same("Karielx", GT_SCOPE_FIELD, "Karielx"));             /* inside a word: no */
    CHECK(same("xKariel", GT_SCOPE_FIELD, "xKariel"));
    CHECK(same("KARIEL!", GT_SCOPE_FIELD, "KRIEL!"));              /* capitals */
    CHECK(same("Karie, rest.", GT_SCOPE_FIELD, "Krie, rest."));    /* the name's other form */
    gtNameSetChoice(named("aveh"), GT_NAME_ORIGINAL);
    CHECK(same("kingdom, Ov.", GT_SCOPE_FIELD, "kingdom, Ovah."));
    CHECK(same("Ov's army", GT_SCOPE_FIELD, "Ovah's army"));
    CHECK(same("Ovenue, Ovg", GT_SCOPE_FIELD, "Ovenue, Ovg"));     /* a longer word */
    CHECK(same("OV OVERAGE", GT_SCOPE_FIELD, "OV OVERAGE"));       /* too short to match in capitals */
    gtNameSetChoice(named("merkava"), GT_NAME_ORIGINAL);
    CHECK(same("MerkobohMap", GT_SCOPE_NAMES, "MerkovaMap"));      /* a menu's squeezed name */
    gtNameSetChoice(named("kahr"), GT_NAME_ORIGINAL);
    CHECK(same("Corl... Corlin Ramsus.", GT_SCOPE_FIELD, "Kohr... Kohran Ramsus.")); /* the longest spelling */
    /* the game's codes stay as they are: a new line, a wait, an escape with a zero argument (the party's first) */
    CHECK(same("Ov\x01" "Corl\x02\x01" "x", GT_SCOPE_FIELD, "Ovah\x01" "Kohr\x02\x01" "x"));
    static const char escaped[] = "\x0F\x05\x00" "Corl";
    char out[64];
    int n = gtNamesApply((const uint8_t*)escaped, GT_SCOPE_FIELD, &codec, (uint8_t*)out, sizeof out);
    snprintf(why, sizeof why, "an escape with a zero argument: %d bytes", n);
    CHECK(n == 8 && !memcmp(out, "\x0F\x05\x00" "Kohr", 8));
    /* escape 0B takes two bytes: the name right after it changes, and a 0 after it ends the text (what follows that
     * is another text's) */
    n = gtNamesApply((const uint8_t*)"\x0F\x0B" "Corl", GT_SCOPE_FIELD, &codec, (uint8_t*)out, sizeof out);
    snprintf(why, sizeof why, "a name after 0F 0B: %d bytes", n);
    EXPECT(n == 7 && !memcmp(out, "\x0F\x0B" "Kohr", 7));
    static const char ended[] = "Corl\x0F\x0B\x00" "Corl";
    n = gtNamesApply((const uint8_t*)ended, GT_SCOPE_FIELD, &codec, (uint8_t*)out, sizeof out);
    snprintf(why, sizeof why, "0F 0B at the text's end: %d bytes", n);
    EXPECT(n == 7 && !memcmp(out, "Kohr\x0F\x0B", 7));
    /* an escape the printer never gets past: the text as it is, whole, wherever its name is */
    static const char* const unknown[] = {"\x0F\x10\x11" "Corl", "Corl\x0F\x10\x11", "Corl\x0F\xFF\x11"};
    for (int i = 0; i < 3; i++) {
        n = gtNamesApply((const uint8_t*)unknown[i], GT_SCOPE_FIELD, &codec, (uint8_t*)out, sizeof out);
        snprintf(why, sizeof why, "an unknown escape, text %d: %d bytes", i, n);
        EXPECT(n == 0);
    }
    /* a letter the font has no glyph for: the disc's text, whole */
    lacking = 'K';
    CHECK(same("Corl and Ov", GT_SCOPE_FIELD, "Corl and Ov"));
    lacking = 0;
    /* no room: the disc's text */
    n = gtNamesApply((const uint8_t*)"Ov", GT_SCOPE_FIELD, &codec, (uint8_t*)out, 4);
    CHECK(n == 0);
    return 0;
}

static int scopes(void) {
    gtNamesSetAll(GT_NAME_DISC);
    int relic = named("relic");
    gtNameSetChoice(relic, GT_NAME_ORIGINAL);
    CHECK(same("Anima Dungen 1", GT_SCOPE_WORLD, "Anima Relik 1"));
    CHECK(same("Vesel of Anima Dungen 1", GT_SCOPE_FIELD, "Anima Relik Dungen 1"));
    CHECK(same("the Vesels of Anima", GT_SCOPE_FIELD, "the Anima Reliks"));
    CHECK(same("a 'Vesel'?", GT_SCOPE_FIELD, "a 'Relik'?"));
    CHECK(same("enemy vesel", GT_SCOPE_FIELD, "enemy vesel"));        /* the ordinary word */
    CHECK(same("Anima Dungen", GT_SCOPE_BATTLE, "Anima Dungen"));     /* the world map's spelling elsewhere */
    gtNameSetChoice(relic, GT_NAME_RETRANSLATION); /* no choice: the disc's */
    CHECK(same("Anima Relik 2", GT_SCOPE_WORLD, "Anima Relik 2"));
    CHECK(same("a 'Relik'", GT_SCOPE_MENUS, "a 'Relik'"));
    return 0;
}

static int oneWay(void) {
    gtNamesSetAll(GT_NAME_DISC);
    int renk = named("renk");
    gtNameSetChoice(renk, GT_NAME_ORIGINAL);
    CHECK(same("Rook A prisoners", GT_SCOPE_FIELD, "Rook A prisoners"));
    CHECK(same("Rook\x01\"GO!!\"", GT_SCOPE_FIELD, "Ronk\x01\"GO!!\""));  /* the speaker's label */
    gtNameSetChoice(renk, GT_NAME_RETRANSLATION); /* no choice: the disc's */
    CHECK(same("Ronk is here", GT_SCOPE_FIELD, "Ronk is here"));
    return 0;
}

static int presets(void) {
    int before = changes;
    gtNamesSetAll(GT_NAME_ORIGINAL);
    CHECK(gtNamesAll() == GT_NAME_ORIGINAL && gtNamesActive() && changes == before + 1);
    unsigned original = gtNamesId();
    gtNameSetChoice(0, GT_NAME_DISC);
    CHECK(gtNamesAll() == -1 && gtNamesId() != original && changes == before + 2);
    gtNameSetChoice(0, GT_NAME_DISC); /* the same choice again: nothing to tell */
    CHECK(changes == before + 2);
    gtNameSetChoice(0, 7); /* no such choice */
    CHECK(gtNameChoice(0) == GT_NAME_DISC);
    gtNamesSetAll(GT_NAME_ORIGINAL);
    CHECK(gtNamesId() == original); /* the same choices, the same texts */
    gtNamesSetAll(GT_NAME_DISC);
    CHECK(gtNamesAll() == GT_NAME_DISC && !gtNamesActive() && !gtNamesChosen());
    return 0;
}

/* A spelling of the player's own (GT_NAME_CUSTOM) in place of either: the name's own forms only (Krie and Kohran
 * stay), a speaker's label keeping its line's end, another spelling of the name (Kelvani), never an ordinary
 * word (Rook), capitals, a letter the font lacks; the spelling kept clean; no spelling, the disc's. */
static int custom(void) {
    int krelian = named("krelian"), kahr = named("kahr"), renk = named("renk"), kelvena = named("kelvena"),
        nortune = named("nortune");
    gtNamesSetAll(GT_NAME_DISC);
    gtNameSetChoice(krelian, GT_NAME_CUSTOM); /* no spelling yet: the disc's */
    CHECK(gtNameChoice(krelian) == GT_NAME_CUSTOM && !gtNamesActive());
    CHECK(same("Kariel", ALL, "Kariel"));
    unsigned before = gtNamesId();
    int told = changes;
    gtNameSetCustom(krelian, "  Bob  ");
    CHECK(!strcmp(gtNameCustom(krelian), "Bob") && gtNamesActive() && changes == told + 1 && gtNamesId() != before);
    CHECK(same("Kriel and Kariel", ALL, "Bob and Bob"));
    CHECK(same("KARIEL", ALL, "BOB"));
    CHECK(same("Karie said", ALL, "Karie said")); /* a form of its own */
    unsigned bob = gtNamesId();
    gtNameSetCustom(krelian, "Bobby");
    CHECK(gtNamesId() != bob); /* another spelling, other texts */
    CHECK(same("Kariel!", ALL, "Bobby!"));

    /* Room for the three capital glyphs and the line's end. */
    gtNameSetCustom(krelian, "\xC3\xA9lo");
    static const uint8_t capitals[] = "KARIEL";
    const char* expected = coded("\xC3\x89LO");
    uint8_t out[5];
    memset(out, 0x5A, sizeof out);
    int n = gtNamesApply(capitals, ALL, &codec, out, 4);
    snprintf(why, sizeof why, "capital custom name with room for its end: %d bytes", n);
    CHECK(n == 4 && !memcmp(out, expected, 4) && out[4] == 0x5A);

    memset(out, 0x5A, sizeof out);
    n = gtNamesApply(capitals, ALL, &codec, out, 3);
    snprintf(why, sizeof why, "capital custom name without room for its end: %d bytes", n);
    CHECK(n == 0 && out[3] == 0x5A);
    gtNameSetCustom(krelian, "Bobby");

    gtNameSetChoice(kahr, GT_NAME_CUSTOM);
    gtNameSetCustom(kahr, "Ka");
    CHECK(same("Kohr, Corl, Kohran and Corlin", ALL, "Ka, Ka, Kohran and Corlin"));

    gtNameSetChoice(renk, GT_NAME_CUSTOM);
    gtNameSetCustom(renk, "Rex");
    CHECK(same("Ronk is here", GT_SCOPE_FIELD, "Rex is here"));
    CHECK(same("Rook A prisoners", GT_SCOPE_FIELD, "Rook A prisoners")); /* the word, not the name */
    CHECK(same("Rook\x01\"GO!!\"", GT_SCOPE_FIELD, "Rex\x01\"GO!!\"")); /* the speaker's label, its end kept */

    gtNameSetChoice(kelvena, GT_NAME_CUSTOM);
    gtNameSetCustom(kelvena, "Kel");
    CHECK(same("Kelvana, Kelvani and Cherubana", ALL, "Kel, Kel and Kel"));

    gtNameSetChoice(nortune, GT_NAME_CUSTOM);
    gtNameSetCustom(nortune, "Nor");
    CHECK(same("Nortane and Noatan, Noatana", ALL, "Nor and Nor, Noatana")); /* Noatana: a form of its own */

    lacking = 'Q'; /* a letter the font has not: the text as the disc has it */
    gtNameSetCustom(nortune, "Qor");
    CHECK(same("in Noatan", ALL, "in Noatan"));
    lacking = 0;

    /* kept: one line, at most GT_NAME_CUSTOM_MAX bytes, never half a character */
    gtNameSetCustom(nortune, "Line\nbreak");
    CHECK(!strcmp(gtNameCustom(nortune), "Line"));
    char longOne[64];
    memset(longOne, 'a', sizeof longOne - 3);
    longOne[GT_NAME_CUSTOM_MAX - 1] = (char)0xC3; /* a two-byte character across the limit */
    longOne[GT_NAME_CUSTOM_MAX] = (char)0xA9;
    longOne[sizeof longOne - 3] = 0;
    gtNameSetCustom(nortune, longOne);
    CHECK(strlen(gtNameCustom(nortune)) == GT_NAME_CUSTOM_MAX - 1);

    /* no spelling: the disc's; the presets give no name its own (Custom is no preset) */
    gtNameSetCustom(kelvena, "");
    CHECK(same("Cherubana", ALL, "Cherubana"));
    gtNamesSetAll(GT_NAME_CUSTOM);
    CHECK(gtNameChoice(krelian) == GT_NAME_CUSTOM && gtNameChoice(named("miang")) != GT_NAME_CUSTOM);
    gtNameSetChoice(krelian, GT_NAME_ORIGINAL); /* the spelling stays for when Custom is chosen again */
    CHECK(!strcmp(gtNameCustom(krelian), "Bobby"));
    gtNamesSetAll(GT_NAME_DISC);
    CHECK(!gtNamesActive());
    return 0;
}

/* A custom spelling that is not valid UTF-8 (settings.ini edited by hand or saved in another encoding): the disc's
 * text, and nothing read past the spelling's end. The longer spelling before each is what lies there. */
static int malformedCustom(void) {
    static const char* const malformed[] = {
        "Bob\x81",    /* a stray continuation byte */
        "K\xE3" "B",  /* a lead byte, then a plain letter */
        "Ren\xE9" "e",
        "K\xC1" "A",  /* a lead byte no character has */
    };
    int krelian = named("krelian");
    gtNamesSetAll(GT_NAME_DISC);
    gtNameSetChoice(krelian, GT_NAME_CUSTOM);
    for (int i = 0; i < (int)(sizeof malformed / sizeof malformed[0]); i++) {
        gtNameSetCustom(krelian, "Rosalinde");
        CHECK(same("Kariel", ALL, "Rosalinde"));
        gtNameSetCustom(krelian, malformed[i]);
        snprintf(why, sizeof why, "malformed spelling %d, as kept", i);
        CHECK(!strcmp(gtNameCustom(krelian), malformed[i]));
        int kept = same("Kariel", ALL, "Kariel");
        size_t n = strlen(why);
        snprintf(why + n, sizeof why - n, ", malformed spelling %d", i);
        EXPECT(kept);
    }
    gtNameSetCustom(krelian, "");
    gtNamesSetAll(GT_NAME_DISC);
    CHECK(!gtNamesActive());
    return 0;
}

/* The Japanese release's spellings (GT_NAME_JAPANESE) in place of either, in its letters: each form its own,
 * a speaker's label keeping its line's end, never an ordinary word (Rook), capitals; a font without the Japanese
 * letters leaves the text as it is. */
static int japaneseNames(void) {
    gtNamesSetAll(GT_NAME_JAPANESE);
    CHECK(gtNamesAll() == GT_NAME_JAPANESE && gtNamesActive());
    CHECK(!strcmp(gtNameSpelling(named("krelian"), GT_NAME_JAPANESE), "カリエル"));
    CHECK(same("Kriel and Kariel", ALL, "カリエル and カリエル"));
    CHECK(same("Hey, Karie!", ALL, "Hey, カリエ!"));
    CHECK(same("Corlin Ramsus, Corl", ALL, "コーラン Ramsus, コール"));
    CHECK(same("Ronk is here", GT_SCOPE_FIELD, "ロンク is here"));
    CHECK(same("Rook A prisoners", GT_SCOPE_FIELD, "Rook A prisoners")); /* the word, not the name */
    CHECK(same("Rook\x01\"GO!!\"", GT_SCOPE_FIELD, "ロンク\x01\"GO!!\"")); /* the speaker's label, its end kept */
    CHECK(same("in NOATAN", ALL, "in ノアタン"));
    CHECK(same("the Vesels of Anima", GT_SCOPE_FIELD, "the アニマの箱"));
    japanese = 0; /* no Japanese letters to be had: the disc's text */
    CHECK(same("Kariel", ALL, "Kariel"));
    japanese = 1;
    gtNamesSetAll(GT_NAME_DISC);
    CHECK(!gtNamesActive());
    return 0;
}

/* The US release's text: the original release's spelling is the disc's own (no choice), the Japanese and a custom
 * spelling replace it alone (the retranslated disc's spellings are no names here: Chorch, Verua stay). */
static int usText(void) {
    gtNamesSetDisc(GT_RELEASE_US);
    CHECK(!gtNamesOffered(GT_NAME_ORIGINAL) && gtNamesOffered(GT_NAME_JAPANESE));
    CHECK(gtNameSpelling(0, GT_NAME_ORIGINAL)[0] == 0 && gtNameSpelling(0, GT_NAME_DISC)[0] != 0);
    char label[96];
    gtNameLabel(named("krelian"), label, sizeof label);
    snprintf(why, sizeof why, "label \"%s\"", label);
    CHECK(!strcmp(label, "Kriel"));
    gtNamesSetAll(GT_NAME_ORIGINAL);
    CHECK(!gtNamesActive());
    CHECK(same("Kariel said", ALL, "Kariel said"));
    int wels = named("wels"), krelian = named("krelian");
    gtNamesSetAll(GT_NAME_JAPANESE);
    CHECK(same("Wols, Verua", ALL, "ウォルス, Verua"));
    CHECK(same("the Chorch", ALL, "the Chorch"));
    gtNamesSetAll(GT_NAME_DISC);
    gtNameSetChoice(krelian, GT_NAME_CUSTOM);
    gtNameSetCustom(krelian, "Bob");
    CHECK(same("Kriel and Kariel", ALL, "Bob and Kariel"));
    gtNameSetChoice(wels, GT_NAME_DISC);
    gtNamesSetAll(GT_NAME_DISC);
    /* An unsupported text: no names change. */
    gtNamesSetDisc(-1);
    gtNamesSetAll(GT_NAME_JAPANESE);
    CHECK(!gtNamesActive() && !gtNamesOffered(GT_NAME_JAPANESE) && gtNameSpelling(0, GT_NAME_DISC)[0] == 0);
    CHECK(same("Kriel", ALL, "Kriel"));
    gtNamesSetAll(GT_NAME_DISC);
    gtNamesSetDisc(GT_RELEASE_RETRANSLATED);
    return 0;
}

/* The Japanese release, including names next to particles, speaker labels, names inside other words,
 * and the other release's text in either direction. */
static int jpText(void) {
    gtNamesSetDisc(GT_RELEASE_JP);
    int k = named("krelian");
    CHECK(gtNamesDisc() == GT_RELEASE_JP);
    CHECK(gtNamesOffered(GT_NAME_CUSTOM) && gtNamesOffered(GT_NAME_ORIGINAL) && !gtNamesOffered(GT_NAME_JAPANESE));
    CHECK(!strcmp(gtNameSpelling(k, GT_NAME_DISC), "カリエル") && !gtNameSpelling(k, GT_NAME_JAPANESE)[0]);
    CHECK(same("カリエルが", GT_SCOPE_FIELD, "カリエルが"));
    gtNamesSetAll(GT_NAME_JAPANESE);
    CHECK(!gtNamesActive());
    gtNamesSetAll(GT_NAME_ORIGINAL);
    CHECK(gtNamesActive());
    CHECK(same("とカリエルがカリエを", GT_SCOPE_FIELD, "とKrielがKrieを"));
    CHECK(same("カリエル\x01「オヴァ！」", GT_SCOPE_FIELD, "Kriel\x01「Ovah！」"));
    CHECK(same("カリエルドとアカリエル", GT_SCOPE_FIELD, "カリエルドとアカリエル"));
    /* A literal after a <name 0> reference changes independently of that reference. */
    const char* name = coded("カリエル");
    uint8_t line[] = {0x0F, 0x05, 0, (uint8_t)name[0], (uint8_t)name[1], (uint8_t)name[2], (uint8_t)name[3], 0};
    uint8_t out[64];
    CHECK(gtNamesApply(line, GT_SCOPE_FIELD, &codec, out, sizeof out) == 9);
    CHECK(!memcmp(out, "\x0F\x05\x00" "Kriel", 9));
    CHECK(same("ロンクはロンク！", GT_SCOPE_FIELD, "ロンクはロンク！"));
    CHECK(same("ロンク\x01「ヴォンド！", GT_SCOPE_FIELD, "Ronk\x01「Vond！"));
    CHECK(same("と礼拝で礼拝堂", GT_SCOPE_FIELD, "とEthasで礼拝堂"));
    CHECK(same("アニマの箱を", GT_SCOPE_FIELD, "Anima Relikを"));
    CHECK(same("アニマの箱ダン", GT_SCOPE_WORLD, "Anima Relik"));
    CHECK(same("「箱」と木箱とその箱を", GT_SCOPE_FIELD, "「Relik」と木箱とその箱を"));
    int g = named("gungany");
    char text[96], want[96];
    snprintf(text, sizeof text, "%sミサ", gtNameSpelling(g, GT_NAME_DISC));
    snprintf(want, sizeof want, "%sミサ", gtNameSpelling(g, GT_NAME_ORIGINAL));
    CHECK(same(text, GT_SCOPE_FIELD, want)); /* this spot is the prefix of a compound */

    discs[GT_RELEASE_US] = 0;
    gtNamesForget();
    CHECK(!gtNamesActive() && !gtNamesOffered(GT_NAME_ORIGINAL));
    gtNameSetCustom(k, "Bob");
    gtNameSetChoice(k, GT_NAME_CUSTOM);
    CHECK(gtNamesActive() && same("カリエルとカリエ", GT_SCOPE_FIELD, "Bobとカリエ"));
    discs[GT_RELEASE_US] = 1;
    gtNamesForget();
    CHECK(same("Kriel said", GT_SCOPE_FIELD | GT_SCOPE_OTHER, "Bob said"));
    CHECK(same("Kriel said", GT_SCOPE_FIELD, "Kriel said"));

    gtNamesSetDisc(GT_RELEASE_US);
    CHECK(same("カリエルが", GT_SCOPE_FIELD | GT_SCOPE_OTHER, "Bobが"));
    CHECK(same("カリエルが", GT_SCOPE_FIELD, "カリエルが"));
    /* Borrowed glyphs from the other release are decoded, but other sources' glyphs stay opaque. */
    name = coded("カリエル");
    uint8_t bank[] = {0xFF, 0xC0, (uint8_t)name[0], (uint8_t)name[1], (uint8_t)name[2], (uint8_t)name[3], 0};
    CHECK(gtNamesApply(bank, GT_SCOPE_FIELD | GT_SCOPE_OTHER, &codec, out, sizeof out) == 4 && !memcmp(out, "Bob", 4));
    CHECK(!gtNamesApply(bank, GT_SCOPE_FIELD, &codec, out, sizeof out));
    gtNameSetChoice(k, GT_NAME_JAPANESE);
    CHECK(!gtNamesApply(bank, GT_SCOPE_FIELD | GT_SCOPE_OTHER, &codec, out, sizeof out)); /* already Japanese */
    gtNameSetCustom(k, "");
    gtNamesSetAll(GT_NAME_DISC);
    gtNamesSetDisc(GT_RELEASE_RETRANSLATED);
    return 0;
}

static int savedChoiceAcrossReleases(void) {
    int krelian = named("krelian");
    gtNamesSetDisc(GT_RELEASE_RETRANSLATED);
    gtNameSetChoice(krelian, GT_NAME_ORIGINAL);
    CHECK(same("Kariel", ALL, "Kriel"));

    gtNamesSetDisc(GT_RELEASE_US);
    CHECK(!gtNamesOffered(GT_NAME_ORIGINAL));
    CHECK(gtNameChoice(krelian) == GT_NAME_ORIGINAL);
    CHECK(gtNamesChosen());
    CHECK(!gtNamesActive());
    CHECK(same("Kriel", ALL, "Kriel"));

    gtNamesSetDisc(GT_RELEASE_RETRANSLATED);
    CHECK(gtNamesOffered(GT_NAME_ORIGINAL));
    CHECK(same("Kariel", ALL, "Kriel"));
    gtNameSetChoice(krelian, GT_NAME_DISC);
    return 0;
}

static int lazyId(void) {
    gtNameSetCustom(0, "Bob");
    gtNameSetChoice(0, GT_NAME_CUSTOM);
    gtNameSetChoice(named("kahr"), GT_NAME_ORIGINAL);
    gtNamesForget();
    snprintf(why, sizeof why, "first names ID after forgetting the release spellings");
    unsigned first = gtNamesId();
    CHECK(gtNamesId() == first);
    gtNamesSetAll(GT_NAME_DISC);
    gtNameSetCustom(0, "");
    return 0;
}

/* A release's discs not there: its choices none (the saved choice stays, the disc's spelling shows); back once
 * they are; a spelling its two spots disagree on: none. */
static int missingDiscs(void) {
    int krelian = named("krelian"), kahr = named("kahr");
    gtNamesSetAll(GT_NAME_ORIGINAL);
    discs[GT_RELEASE_US] = 0;
    gtNamesForget();
    CHECK(!gtNamesOffered(GT_NAME_ORIGINAL) && !gtNamesActive() && gtNamesAll() == GT_NAME_ORIGINAL);
    CHECK(gtNameSpelling(krelian, GT_NAME_ORIGINAL)[0] == 0);
    char label[96];
    gtNameLabel(krelian, label, sizeof label);
    CHECK(!strcmp(label, "Kariel"));
    CHECK(same("Kariel said", ALL, "Kariel said"));
    discs[GT_RELEASE_US] = 1;
    gtNamesForget();
    CHECK(gtNamesActive() && same("Kariel said", ALL, "Kriel said"));
    gtNamesSetAll(GT_NAME_JAPANESE);
    discs[GT_RELEASE_JP] = 0;
    gtNamesForget();
    CHECK(!gtNamesOffered(GT_NAME_JAPANESE) && !gtNamesActive());
    discs[GT_RELEASE_JP] = 1;
    gtNamesForget();
    CHECK(gtNamesOffered(GT_NAME_JAPANESE) && gtNamesActive());
    /* the disc's own spellings not to be read: nothing changes */
    discs[GT_RELEASE_RETRANSLATED] = 0;
    gtNamesForget();
    CHECK(!gtNamesActive() && gtNameSpelling(krelian, GT_NAME_DISC)[0] == 0);
    discs[GT_RELEASE_RETRANSLATED] = 1;
    disagreeName = kahr, disagreeRelease = GT_RELEASE_US;
    gtNamesForget();
    snprintf(why, sizeof why, "disagreeing spots: \"%s\"", gtNameSpelling(kahr, GT_NAME_ORIGINAL));
    CHECK(gtNameSpelling(kahr, GT_NAME_ORIGINAL)[0] == 0 && gtNameSpelling(krelian, GT_NAME_ORIGINAL)[0] != 0);
    disagreeName = disagreeRelease = -1;
    gtNamesForget();
    gtNamesSetAll(GT_NAME_DISC);
    return 0;
}

static int party(void) {
    gtNamesSetDisc(GT_RELEASE_US);
    gtNamesSetAll(GT_NAME_DISC);
    int count = 0;
    for (int i = 0; i < gtNamesCount(); i++) {
        if (gtNameGroup(i) != GT_NAMES_PARTY) continue;
        const GtSpot* spot = gtNameSpot(i, 0, GT_RELEASE_US, 0);
        CHECK(spot && spot->kind == GT_SPOT_PARTY && spot->entry < GT_PARTY_MEMBERS);
        CHECK(!gtPartyName(spot->entry)[0]);
        gtNameSetChoice(i, GT_NAME_JAPANESE);
        CHECK(!strcmp(gtPartyName(spot->entry), gtNameSpelling(i, GT_NAME_JAPANESE)));
        gtNameSetCustom(i, "Rin");
        gtNameSetChoice(i, GT_NAME_CUSTOM);
        CHECK(!strcmp(gtPartyName(spot->entry), "Rin"));
        CHECK(same(gtNameSpelling(i, GT_NAME_DISC), GT_SCOPE_FIELD, "Rin"));
        CHECK(!strcmp(gtPartyName(9), gtPartyName(2)) && !strcmp(gtPartyName(10), gtPartyName(6)));
        gtNameSetChoice(i, GT_NAME_DISC);
        count++;
    }
    CHECK(count == GT_PARTY_MEMBERS && !gtPartyName(-1)[0] && !gtPartyName(11)[0]);
    int first = named("fei");
    CHECK(gtPartyNameFits("123456789") && !gtPartyNameFits("1234567890"));
    CHECK(gtPartyNameFits("アイウエオカ") && !gtPartyNameFits("アイウエオカキ"));
    CHECK(gtPartyNameFits("アイウエ123") && !gtPartyNameFits("アイウエ1234"));
    CHECK(gtPartyNameFits("アイウエｱｴﾘ") && !gtPartyNameFits("アイウエｱｴﾘ1"));
    gtNameSetCustom(first, "1234567890");
    CHECK(!strcmp(gtNameCustom(first), "Rin"));
    gtNamesSetDisc(GT_RELEASE_JP);
    gtNameSetChoice(first, GT_NAME_ORIGINAL);
    CHECK(!strcmp(gtPartyName(0), gtNameSpelling(first, GT_NAME_ORIGINAL)));
    gtNameSetChoice(first, GT_NAME_CUSTOM);
    CHECK(!strcmp(gtPartyName(0), "Rin"));
    gtNamesSetAll(GT_NAME_DISC);
    CHECK(!gtPartyName(0)[0]);
    return 0;
}

int main(void) {
    /* The environment supplies the stored choices and raw spelling before the first load. */
    const char trimmed[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    if (SDL_setenv_unsafe("XG_SETTINGS", "none", 1) != 0 ||
        SDL_setenv_unsafe("XG_NAME_MIANG", "3", 1) != 0 ||
        SDL_setenv_unsafe("XG_NAME_KRELIAN", "4", 1) != 0 ||
        SDL_setenv_unsafe("XG_NAME_KRELIAN_CUSTOM", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\xC3", 1) != 0) return 2;
    int bad = table();
    if (!bad) {
        snprintf(why, sizeof why, "XG_NAME_MIANG=3");
        int miang = named("miang"), krelian = named("krelian"), rest = 1;
        for (int i = 0; i < gtNamesCount(); i++) {
            if (i != miang && i != krelian) rest &= gtNameChoice(i) == GT_NAME_DISC && gtNameCustom(i)[0] == 0;
        }
        /* no disc's text yet: nothing changes, but the choice is there (the text goes through the names, which are
         * told the disc there) */
        int before = gtNamesActive(), chosen = gtNamesChosen();
        gtNamesSetDisc(GT_RELEASE_RETRANSLATED);
        if (gtNameChoice(miang) != GT_NAME_JAPANESE || !rest || before || !chosen || !gtNamesActive()) {
            fprintf(stderr, "line %d: the environment's choice (%s)\n", __LINE__, why);
            bad = 1;
        }
        checks++;
        snprintf(why, sizeof why, "stored Krelian spelling with an incomplete UTF-8 tail");
        CHECK(gtNameChoice(krelian) == GT_NAME_CUSTOM);
        CHECK(!strcmp(gtNameCustom(krelian), trimmed));
        CHECK(same("Kariel", ALL, trimmed));
        const char complete[] = "Kariel\xC3\xA9";
        gtNameSetCustom(krelian, complete);
        CHECK(!strcmp(gtNameCustom(krelian), complete));
        gtNameSetCustom(krelian, "");
        gtNameSetChoice(krelian, GT_NAME_DISC);
    }
    if (!bad) bad = spellings();
    if (!bad) bad = edges();
    if (!bad) bad = scopes();
    if (!bad) bad = oneWay();
    if (!bad) bad = roundTrips();
    if (!bad) bad = presets();
    if (!bad) bad = custom();
    if (!bad) bad = malformedCustom();
    if (!bad) bad = japaneseNames();
    if (!bad) bad = usText();
    if (!bad) bad = jpText();
    if (!bad) bad = savedChoiceAcrossReleases();
    if (!bad) bad = lazyId();
    if (!bad) bad = missingDiscs();
    if (!bad) bad = party();
    printf("gametext_namestest: %d checks, %s\n", checks, bad || failures ? "FAILED" : "ok");
    return bad || failures ? 1 : 0;
}
