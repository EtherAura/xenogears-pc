/* Names as the player spells them (system/gametext_names.c): the table's own round trips, word edges, capitals,
 * the longest spelling, the tables a spelling is changed in, one-way spellings, the game's codes kept, the presets
 * and the settings. A synthetic font (ASCII codes, the game's control codes below 0x10); no disc, GPU or window. */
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

static int lacking; /* a character the font has no glyph for (0: none) */

static int decode(void* ctx, const uint8_t* s, int* length) {
    (void)ctx;
    *length = 1;
    if (s[0] >= 0x80) return -1;
    return s[0] >= 0x20 ? s[0] : 0;
}

static int encode(void* ctx, unsigned cp, uint8_t out[3]) {
    (void)ctx;
    if (cp < 0x20 || cp >= 0x7F || (int)cp == lacking) return 0;
    out[0] = (uint8_t)cp;
    return 1;
}

static const GtNamesCodec codec = {decode, encode, NULL};

static int named(const char* key) {
    for (int i = 0; i < gtNamesCount(); i++) {
        if (!strcmp(gtNameKey(i), key)) return i;
    }
    fprintf(stderr, "no name %s\n", key);
    exit(2);
}

/* `text` (bytes, end code after) in a table of `scope`: the text the game is given. */
static const char* apply(const char* text, unsigned scope) {
    static char out[4096];
    int n = gtNamesApply((const uint8_t*)text, scope, &codec, (uint8_t*)out, sizeof out);
    if (n == 0) return text;
    if (out[n - 1] != 0) return "(no end code)";
    return out;
}

static int same(const char* text, unsigned scope, const char* want) {
    const char* got = apply(text, scope);
    snprintf(why, sizeof why, "\"%s\" gave \"%s\", not \"%s\"", text, got, want);
    return !strcmp(got, want);
}

#define ALL (GT_SCOPE_FIELD | GT_SCOPE_WORLD | GT_SCOPE_BATTLE | GT_SCOPE_MENUS | GT_SCOPE_NAMES)

static int table(void) {
    int n = gtNamesCount();
    CHECK(n > 40);
    for (int i = 0; i < n; i++) {
        const char *key = gtNameKey(i), *o = gtNameSpelling(i, GT_NAME_ORIGINAL), *r = gtNameSpelling(i, GT_NAME_RETRANSLATION);
        snprintf(why, sizeof why, "name %d %s", i, key);
        CHECK(key[0] != '\0' && strlen(key) < 32 && o[0] != '\0' && r[0] != '\0' && strcmp(o, r) != 0);
        CHECK(gtNameGroup(i) >= 0 && gtNameGroup(i) < GT_NAMES_GROUPS);
        for (int j = 0; j < i; j++) {
            snprintf(why, sizeof why, "names %s and %s", key, gtNameKey(j));
            CHECK(strcmp(key, gtNameKey(j)) != 0);
            CHECK(strcmp(o, gtNameSpelling(j, GT_NAME_ORIGINAL)) != 0);
            CHECK(strcmp(r, gtNameSpelling(j, GT_NAME_RETRANSLATION)) != 0);
        }
    }
    return 0;
}

/* Every name's own spellings, each way, in dialogue: nothing else's spelling takes them. */
static int roundTrips(void) {
    char text[200], want[200];
    gtNamesSetAll(GT_NAME_ORIGINAL);
    for (int i = 0; i < gtNamesCount(); i++) {
        snprintf(text, sizeof text, "Hm, %s's here.", gtNameSpelling(i, GT_NAME_RETRANSLATION));
        snprintf(want, sizeof want, "Hm, %s's here.", gtNameSpelling(i, GT_NAME_ORIGINAL));
        /* a spelling that is an ordinary word stays (Rank A prisoners): only its label changes back */
        if (!strcmp(gtNameKey(i), "renk") || !strcmp(gtNameKey(i), "vind")) strcpy(want, text);
        CHECK(same(text, GT_SCOPE_FIELD, want));
    }
    gtNamesSetAll(GT_NAME_RETRANSLATION);
    for (int i = 0; i < gtNamesCount(); i++) {
        snprintf(text, sizeof text, "Hm, %s's here.", gtNameSpelling(i, GT_NAME_ORIGINAL));
        snprintf(want, sizeof want, "Hm, %s's here.", gtNameSpelling(i, GT_NAME_RETRANSLATION));
        CHECK(same(text, GT_SCOPE_FIELD, want));
    }
    return 0;
}

static int words(void) {
    gtNamesSetAll(GT_NAME_DISC);
    CHECK(!gtNamesActive());
    CHECK(same("Karellen said", GT_SCOPE_FIELD, "Karellen said")); /* the disc's spelling: nothing changes */
    gtNameSetChoice(named("krelian"), GT_NAME_ORIGINAL);
    CHECK(gtNamesActive());
    CHECK(same("Karellen said", GT_SCOPE_FIELD, "Krelian said"));
    CHECK(same("\"Karellen...?\"", GT_SCOPE_FIELD, "\"Krelian...?\""));
    CHECK(same("two Karellens", GT_SCOPE_FIELD, "two Krelians"));      /* a plural s */
    CHECK(same("Karellenx", GT_SCOPE_FIELD, "Karellenx"));             /* inside a word: no */
    CHECK(same("xKarellen", GT_SCOPE_FIELD, "xKarellen"));
    CHECK(same("KARELLEN!", GT_SCOPE_FIELD, "KRELIAN!"));              /* capitals */
    CHECK(same("Karel, rest.", GT_SCOPE_FIELD, "Krel, rest."));        /* the name's other form */
    gtNameSetChoice(named("aveh"), GT_NAME_ORIGINAL);
    CHECK(same("kingdom, Av.", GT_SCOPE_FIELD, "kingdom, Aveh."));
    CHECK(same("Av's army", GT_SCOPE_FIELD, "Aveh's army"));
    CHECK(same("Avenue, Avg", GT_SCOPE_FIELD, "Avenue, Avg"));         /* a longer word */
    CHECK(same("AV AVERAGE", GT_SCOPE_FIELD, "AV AVERAGE"));           /* too short to match in capitals */
    gtNameSetChoice(named("merkava"), GT_NAME_ORIGINAL);
    CHECK(same("MerkabahMap", GT_SCOPE_NAMES, "MerkavaMap"));          /* a menu's squeezed name */
    gtNameSetChoice(named("kahr"), GT_NAME_ORIGINAL);
    CHECK(same("Carl... Carlin Ramsus.", GT_SCOPE_FIELD, "Kahr... Kahran Ramsus.")); /* the longest spelling */
    /* the game's codes stay as they are: a new line, a wait, an escape with a zero argument (the party's first) */
    CHECK(same("Av\x01" "Carl\x02\x01" "x", GT_SCOPE_FIELD, "Aveh\x01" "Kahr\x02\x01" "x"));
    static const char escaped[] = "\x0F\x05\x00" "Carl";
    char out[64];
    int n = gtNamesApply((const uint8_t*)escaped, GT_SCOPE_FIELD, &codec, (uint8_t*)out, sizeof out);
    snprintf(why, sizeof why, "an escape with a zero argument: %d bytes", n);
    CHECK(n == 8 && !memcmp(out, "\x0F\x05\x00" "Kahr", 8));
    /* a letter the font has no glyph for: the disc's text, whole */
    lacking = 'K';
    CHECK(same("Carl and Av", GT_SCOPE_FIELD, "Carl and Av"));
    lacking = 0;
    /* no room: the disc's text */
    n = gtNamesApply((const uint8_t*)"Av", GT_SCOPE_FIELD, &codec, (uint8_t*)out, 4);
    CHECK(n == 0);
    return 0;
}

static int scopes(void) {
    gtNamesSetAll(GT_NAME_DISC);
    int relic = named("relic");
    gtNameSetChoice(relic, GT_NAME_ORIGINAL);
    CHECK(same("Anima Dungeon 1", GT_SCOPE_WORLD, "Anima Relic 1"));
    CHECK(same("Vessel of Anima Dungeon 1", GT_SCOPE_FIELD, "Anima Relic Dungeon 1"));
    CHECK(same("the Vessels of Anima", GT_SCOPE_FIELD, "the Anima Relics"));
    CHECK(same("a 'Vessel'?", GT_SCOPE_FIELD, "a 'Relic'?"));
    CHECK(same("enemy vessel", GT_SCOPE_FIELD, "enemy vessel"));        /* the ordinary word */
    CHECK(same("Anima Dungeon", GT_SCOPE_BATTLE, "Anima Dungeon"));     /* the world map's spelling elsewhere */
    gtNameSetChoice(relic, GT_NAME_RETRANSLATION);
    CHECK(same("Anima Relic 2", GT_SCOPE_WORLD, "Anima Dungeon 2"));
    CHECK(same("the Anima Relic", GT_SCOPE_FIELD, "the Vessel of Anima"));
    CHECK(same("a 'Relic'", GT_SCOPE_MENUS, "a 'Vessel'"));
    return 0;
}

static int oneWay(void) {
    gtNamesSetAll(GT_NAME_DISC);
    int renk = named("renk");
    gtNameSetChoice(renk, GT_NAME_ORIGINAL);
    CHECK(same("Rank A prisoners", GT_SCOPE_FIELD, "Rank A prisoners"));
    CHECK(same("Rank\x01\"GO!!\"", GT_SCOPE_FIELD, "Renk\x01\"GO!!\""));  /* the speaker's label */
    gtNameSetChoice(renk, GT_NAME_RETRANSLATION);
    CHECK(same("Renk is here", GT_SCOPE_FIELD, "Rank is here"));
    CHECK(same("Renk\x01\"GO!!\"", GT_SCOPE_FIELD, "Rank\x01\"GO!!\""));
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
    CHECK(gtNamesAll() == GT_NAME_DISC && !gtNamesActive());
    return 0;
}

int main(void) {
    /* the settings: none written; one name chosen through the environment as through settings.ini */
    if (SDL_setenv_unsafe("XG_SETTINGS", "none", 1) != 0 || SDL_setenv_unsafe("XG_NAME_MIANG", "2", 1) != 0) return 2;
    int bad = table();
    if (!bad) {
        snprintf(why, sizeof why, "XG_NAME_MIANG=2");
        if (gtNameChoice(named("miang")) != GT_NAME_RETRANSLATION || gtNameChoice(named("krelian")) != GT_NAME_DISC ||
            !gtNamesActive()) {
            fprintf(stderr, "line %d: the environment's choice (%s)\n", __LINE__, why);
            bad = 1;
        }
        checks++;
    }
    if (!bad) bad = words();
    if (!bad) bad = scopes();
    if (!bad) bad = oneWay();
    if (!bad) bad = roundTrips();
    if (!bad) bad = presets();
    printf("gametext_namestest: %d checks, %s\n", checks, bad || failures ? "FAILED" : "ok");
    return bad || failures ? 1 : 0;
}
