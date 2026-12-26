/*
 * Names as the player wants them spelt (gametext.h "names"; xg-1p6wc, xg-c8cch).
 *
 * A fan retranslation renames some of the original English release's people,
 * places and terms. Per name the player keeps the disc's spelling, or has the
 * original English release's, the Japanese release's or a spelling of
 * their own.
 *
 * No spelling is the port's: each is read off the player's own discs
 * (gametext.c gtNamesEntry), the running disc's from it, the original
 * release's from its own US discs, the Japanese release's from its discs. A
 * spot is where a spelling is in a release's text (a text entry, the word it
 * starts at, its words or characters): numbers only. Each spelling is read at
 * two spots where it has two (one disc text has it in one place only) and
 * kept when they agree; a release's discs not there, its choice is none.
 *
 * The spots: work/names/spots.py (local), from the texts of the player's own
 * images exported as packs: the release's, every version of the
 * retranslated discs (at each spot each has the name, its spelling or, where
 * a version keeps it, the original's) and the Japanese release's. The names
 * are the ones the texts spell otherwise, compared entry by entry
 *; left out: names the retranslation spells one way here and
 * another there, the release's own misspellings of a name, and ability names
 * the rebalance replaced.
 *
 * A Latin spelling is matched as a word: not after a letter, and before no letter
 * but a capital (the squeezed names of a menu: a name and the next word) or a
 * plural s; in capitals too where it has CAPS_MIN letters or more. The
 * longest spelling at a place wins (a name's longer form before the name). A
 * Japanese name can touch particles without spaces. Match at changes of
 * script, so a shorter name inside a run of katakana stays untouched. A
 * name also used as an ordinary word changes only as a speaker's label
 * (the name, a new line, the dialogue's opening quote). A
 * Japanese spelling is shown with the Japanese release's letters where the
 * running font has none (gametext.c namesEncode: that disc's font, as its
 * text is shown).
 */

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "gametext.h"
#include "settings.h"

#define NOT_WORLD (GT_SCOPE_FIELD | GT_SCOPE_BATTLE | GT_SCOPE_MENUS | GT_SCOPE_NAMES)
#define ONEWAY 0x100 /* the retranslation's spelling is an ordinary word there: never looked for */
#define LABEL 0x200  /* the name as a speaker's label: its spelling, a new line, the quote (no spots: the name's) */
#define ALIAS 0x400  /* another spelling of the name (the release's misspelling): a custom spelling replaces it too */
#define OWN 0x800    /* a form of its own (a short or long form): a custom spelling leaves it as the text has it */
#define JP_LABEL_ONLY 0x1000 /* the Japanese spelling also means a prisoner's rank */
#define CAPS_MIN 3   /* a spelling this long matches in capitals too */

/* Spots on Disc 1 (gametext.h GtSpot): a field's dialogue entry, a table's (the kernel's 01/07 members, the menus'
 * bundles, the battle's common members and sets, the world map's files); _CHARS: that many characters of a longer
 * word. */
#define FIELD(f, e, w, n) {GT_SPOT_FIELD, 1, f, 0, e, w, n, 0}
#define FIELD_CHARS(f, e, w, c) {GT_SPOT_FIELD, 1, f, 0, e, w, 1, c}
#define KERNEL(m, e, w, n) {GT_KIND_KERNEL, 1, 7, m, e, w, n, 0}
#define MENU(f, m, e, w, n) {GT_KIND_MENU, 1, f, m, e, w, n, 0}
#define COMMON(m, e, w, n) {GT_KIND_BATTLE_COMMON, 1, 3, m, e, w, n, 0}
#define BATTLE(f, e, w, n) {GT_KIND_BATTLE_SET, 1, f, 0, e, w, n, 0}
#define WORLD(f, e, w, n) {GT_KIND_WORLD, 1, f, 0, e, w, n, 0}

#define FORMS 4
typedef struct {
    unsigned flags;              /* GT_SCOPE_* (0: every table), ONEWAY; past the first: LABEL, ALIAS or OWN */
    GtSpot at[GT_RELEASES][2];   /* where its spelling is in each release's text (disc 0: no spot) */
} Form;

typedef struct {
    const char* key;
    int group;
    Form forms[FORMS];
} Term;

/* A party spelling is the entire name from the initial game state, including punctuation. */
#define MEMBER(n) {GT_SPOT_PARTY, 1, 3, 0, n, 0, 1, 0}
#define PARTY(key, n) {key, GT_NAMES_PARTY, {{0, {{MEMBER(n)}, {MEMBER(n)}, {MEMBER(n)}}}}}

/* clang-format off */
static const Term terms[] = {
    PARTY("fei", 0), PARTY("elly", 1), PARTY("citan", 2), PARTY("bart", 3), PARTY("billy", 4),
    PARTY("rico", 5), PARTY("emeralda", 6), PARTY("chuchu", 7), PARTY("maria", 8),
    {"krelian", GT_NAMES_PEOPLE, {{0, {{FIELD(273, 181, 0, 1), FIELD(674, 14, 0, 1)}, {FIELD(273, 181, 0, 1), FIELD(674, 14, 0, 1)}, {FIELD(674, 14, 0, 1), FIELD(273, 181, 0, 1)}}}, {OWN, {{FIELD(674, 13, 2, 1), FIELD(679, 0, 9, 1)}, {FIELD(674, 13, 2, 1), FIELD(674, 12, 12, 1)}, {FIELD(674, 13, 2, 1), FIELD(679, 0, 4, 1)}}}}},
    {"miang", GT_NAMES_PEOPLE, {{0, {{FIELD(273, 120, 0, 1), FIELD(179, 14, 0, 1)}, {FIELD(273, 120, 0, 1), FIELD(179, 14, 0, 1)}, {FIELD(179, 14, 0, 1), FIELD(273, 120, 0, 1)}}}}},
    {"kahr", GT_NAMES_PEOPLE, {{0, {{FIELD(287, 72, 1, 1), FIELD(288, 87, 9, 1)}, {FIELD(287, 72, 1, 1), FIELD(86, 81, 4, 1)}, {FIELD(287, 72, 1, 1), FIELD(288, 87, 10, 1)}}}, {OWN, {{FIELD(86, 81, 5, 1), FIELD(288, 63, 16, 1)}, {FIELD(86, 81, 5, 1), FIELD(288, 63, 16, 1)}, {FIELD(86, 81, 4, 1), FIELD(288, 63, 11, 1)}}}}},
    {"elhaym", GT_NAMES_PEOPLE, {{0, {{FIELD(507, 27, 1, 1), FIELD(507, 29, 1, 1)}, {FIELD(507, 27, 1, 1), FIELD(507, 29, 1, 1)}, {FIELD(507, 27, 1, 1), FIELD(507, 18, 1, 1)}}}}},
    {"jessie", GT_NAMES_PEOPLE, {{0, {{FIELD(288, 144, 0, 1), FIELD(288, 85, 0, 1)}, {FIELD(288, 144, 0, 1), FIELD(288, 45, 0, 1)}, {FIELD(288, 144, 0, 1), FIELD(288, 85, 0, 1)}}}}},
    {"maison", GT_NAMES_PEOPLE, {{0, {{FIELD(288, 6, 0, 1), FIELD(287, 64, 0, 1)}, {FIELD(288, 6, 0, 1), FIELD(287, 64, 0, 1)}, {FIELD(287, 64, 0, 1), FIELD(288, 6, 0, 1)}}}}},
    {"alice", GT_NAMES_PEOPLE, {{0, {{FIELD(12, 19, 0, 1), FIELD(12, 18, 0, 1)}, {FIELD(12, 19, 0, 1), FIELD(12, 18, 0, 1)}, {KERNEL(18, 15, 0, 1), FIELD(12, 19, 0, 1)}}}}},
    {"vanderkaum", GT_NAMES_PEOPLE, {{0, {{FIELD(186, 6, 0, 1), FIELD(186, 5, 0, 1)}, {FIELD(186, 6, 0, 1), FIELD(186, 5, 0, 1)}, {FIELD(186, 6, 0, 1), FIELD(186, 5, 0, 1)}}}}},
    {"kelvena", GT_NAMES_PEOPLE, {{0, {{FIELD(273, 124, 0, 1), FIELD(273, 119, 0, 1)}, {BATTLE(116, 4, 0, 1), FIELD(273, 124, 0, 1)}, {BATTLE(116, 4, 0, 1), BATTLE(112, 19, 0, 1)}}}, {ONEWAY | ALIAS, {{BATTLE(116, 4, 0, 1), BATTLE(112, 19, 0, 1)}, {BATTLE(116, 4, 0, 1), FIELD(273, 124, 0, 1)}, {BATTLE(116, 4, 0, 1), BATTLE(112, 19, 0, 1)}}}}},
    {"tolone", GT_NAMES_PEOPLE, {{0, {{BATTLE(116, 2, 0, 1), BATTLE(116, 5, 0, 1)}, {BATTLE(116, 2, 0, 1), BATTLE(116, 5, 0, 1)}, {BATTLE(116, 2, 0, 1), BATTLE(116, 5, 0, 1)}}}}},
    {"razael", GT_NAMES_PEOPLE, {{0, {{FIELD(655, 9, 9, 1), FIELD(655, 19, 15, 1)}, {FIELD(655, 9, 9, 1), FIELD(655, 8, 13, 1)}, {FIELD(655, 8, 6, 1), FIELD(655, 9, 3, 1)}}}}},
    {"medena", GT_NAMES_PEOPLE, {{0, {{FIELD(596, 21, 0, 1), FIELD(596, 22, 0, 1)}, {FIELD(596, 21, 0, 1), FIELD(596, 22, 0, 1)}, {FIELD(596, 21, 0, 1), FIELD(596, 22, 0, 1)}}}}},
    {"suzarn", GT_NAMES_PEOPLE, {{0, {{FIELD(211, 48, 8, 1), FIELD(211, 70, 23, 1)}, {FIELD(211, 48, 8, 1), FIELD(211, 70, 23, 1)}, {FIELD(211, 70, 19, 1), FIELD(211, 48, 4, 1)}}}}},
    {"helmholz", GT_NAMES_PEOPLE, {{0, {{FIELD(80, 0, 0, 1), FIELD(80, 9, 0, 1)}, {FIELD(80, 0, 0, 1), FIELD(80, 9, 0, 1)}, {FIELD(80, 0, 0, 1), FIELD(80, 12, 0, 1)}}}}},
    {"stratski", GT_NAMES_PEOPLE, {{0, {{FIELD(80, 10, 0, 1), FIELD(80, 8, 0, 1)}, {FIELD(80, 10, 0, 1), FIELD(80, 8, 0, 1)}, {FIELD(80, 10, 0, 1), FIELD(80, 8, 0, 1)}}}}},
    {"jerico", GT_NAMES_PEOPLE, {{0, {{FIELD(287, 74, 6, 1), FIELD(287, 32, 6, 1)}, {FIELD(287, 74, 6, 1), FIELD(287, 32, 6, 1)}, {FIELD(287, 74, 3, 1), FIELD(287, 12, 11, 1)}}}}},
    {"broyer", GT_NAMES_PEOPLE, {{0, {{FIELD(80, 16, 0, 1), FIELD(80, 2, 0, 1)}, {FIELD(80, 16, 0, 1), FIELD(80, 2, 0, 1)}, {FIELD(80, 16, 0, 1), FIELD(80, 2, 0, 1)}}}}},
    {"taura", GT_NAMES_PEOPLE, {{0, {{WORLD(110, 20, 0, 1), WORLD(121, 20, 0, 1)}, {WORLD(110, 20, 0, 1), WORLD(121, 20, 0, 1)}, {WORLD(110, 20, 0, 1), WORLD(121, 20, 0, 1)}}}}},
    {"martle", GT_NAMES_PEOPLE, {{0, {{FIELD(286, 24, 3, 1), FIELD(286, 10, 9, 1)}, {FIELD(286, 24, 3, 1), FIELD(286, 10, 9, 1)}, {FIELD(286, 24, 3, 1), FIELD(286, 26, 1, 1)}}}}},
    {"falkon", GT_NAMES_PEOPLE, {{0, {{FIELD(292, 35, 2, 1), FIELD(181, 0, 0, 1)}, {FIELD(181, 0, 0, 1), FIELD(292, 35, 2, 1)}, {FIELD(181, 0, 0, 1), FIELD(181, 1, 0, 1)}}}}},
    {"farrant", GT_NAMES_PEOPLE, {{0, {{FIELD(186, 12, 1, 1), FIELD(292, 35, 4, 1)}, {FIELD(186, 12, 1, 1), FIELD(292, 35, 4, 1)}, {FIELD(186, 12, 1, 1), FIELD(292, 35, 7, 1)}}}}},
    {"renk", GT_NAMES_PEOPLE, {{ONEWAY | JP_LABEL_ONLY, {{FIELD(80, 17, 0, 1), FIELD(80, 15, 0, 1)}, {FIELD(80, 17, 0, 1), FIELD(211, 88, 5, 1)}, {FIELD(80, 17, 0, 1), FIELD(211, 87, 2, 1)}}}, {LABEL, {{{0}}}}}},
    {"vind", GT_NAMES_PEOPLE, {{ONEWAY, {{FIELD(186, 12, 2, 1)}, {KERNEL(18, 128, 0, 1), BATTLE(146, 0, 0, 1)}, {FIELD(186, 12, 2, 1)}}}, {LABEL, {{{0}}}}}},
    {"aveh", GT_NAMES_PLACES, {{0, {{WORLD(110, 11, 1, 1), WORLD(121, 11, 1, 1)}, {WORLD(110, 11, 1, 1), WORLD(121, 11, 1, 1)}, {WORLD(110, 11, 0, 1), WORLD(121, 11, 0, 1)}}}}},
    {"bledavik", GT_NAMES_PLACES, {{0, {{WORLD(110, 11, 0, 1), WORLD(121, 11, 0, 1)}, {WORLD(110, 11, 0, 1), WORLD(121, 11, 0, 1)}, {FIELD(273, 15, 0, 1), FIELD(80, 5, 2, 1)}}}}},
    {"thames", GT_NAMES_PLACES, {{0, {{WORLD(110, 14, 0, 1), WORLD(121, 14, 0, 1)}, {WORLD(110, 14, 0, 1), WORLD(121, 14, 0, 1)}, {WORLD(110, 14, 0, 1), WORLD(121, 14, 0, 1)}}}}},
    {"nortune", GT_NAMES_PLACES, {{0, {{WORLD(110, 12, 0, 1), WORLD(121, 12, 0, 1)}, {WORLD(110, 12, 0, 1), WORLD(121, 12, 0, 1)}, {FIELD(211, 108, 4, 1), FIELD(273, 18, 1, 1)}}}, {OWN, {{FIELD(211, 108, 5, 1), FIELD(211, 109, 6, 1)}, {FIELD(211, 108, 5, 1), FIELD(211, 109, 6, 1)}, {FIELD(211, 108, 4, 1), FIELD(273, 18, 1, 1)}}}}},
    {"ignas", GT_NAMES_PLACES, {{0, {{WORLD(110, 27, 0, 1), WORLD(121, 27, 0, 1)}, {WORLD(110, 27, 0, 1), WORLD(121, 27, 0, 1)}, {FIELD(273, 52, 2, 1), FIELD(273, 10, 0, 1)}}}}},
    {"etrenank", GT_NAMES_PLACES, {{0, {{FIELD(273, 135, 9, 1), FIELD(273, 169, 5, 1)}, {FIELD(273, 135, 12, 1), FIELD(273, 169, 12, 1)}, {FIELD(273, 135, 2, 1), FIELD(273, 169, 0, 1)}}}}},
    {"merkava", GT_NAMES_PLACES, {{0, {{WORLD(110, 30, 0, 1), WORLD(121, 30, 0, 1)}, {WORLD(110, 30, 0, 1), WORLD(121, 30, 0, 1)}, {WORLD(110, 30, 0, 1), WORLD(121, 30, 0, 1)}}}}},
    {"mahanon", GT_NAMES_PLACES, {{0, {{WORLD(110, 25, 0, 1), WORLD(121, 25, 0, 1)}, {WORLD(110, 25, 0, 1), WORLD(121, 25, 0, 1)}, {WORLD(110, 25, 0, 1), WORLD(121, 25, 0, 1)}}}}},
    {"aquvy", GT_NAMES_PLACES, {{0, {{FIELD(273, 73, 7, 1), FIELD(273, 37, 3, 1)}, {FIELD(273, 73, 6, 1), FIELD(273, 37, 1, 1)}, {FIELD(273, 73, 0, 1), FIELD(273, 37, 0, 1)}}}}},
    {"golgoda", GT_NAMES_PLACES, {{0, {{WORLD(110, 35, 0, 1), WORLD(121, 35, 0, 1)}, {WORLD(110, 35, 0, 1), WORLD(121, 35, 0, 1)}, {WORLD(110, 35, 0, 1), WORLD(121, 35, 0, 1)}}}}},
    {"elru", GT_NAMES_PLACES, {{0, {{FIELD(179, 8, 11, 1), FIELD(273, 102, 12, 1)}, {FIELD(273, 102, 14, 1), FIELD(179, 8, 11, 1)}, {FIELD(179, 8, 9, 1), FIELD(273, 102, 9, 1)}}}}},
    {"kadomony", GT_NAMES_PLACES, {{0, {{FIELD(669, 43, 5, 1), FIELD(669, 4, 5, 1)}, {FIELD(669, 43, 4, 1), FIELD(669, 4, 5, 1)}, {FIELD(669, 43, 1, 1), FIELD(669, 4, 1, 1)}}}}},
    {"yamoto", GT_NAMES_PLACES, {{0, {{KERNEL(24, 41, 0, 1)}, {KERNEL(18, 105, 0, 1), KERNEL(24, 41, 0, 1)}, {KERNEL(18, 105, 0, 1), FIELD(685, 15, 0, 1)}}}}},
    {"ethos", GT_NAMES_TERMS, {{0, {{WORLD(110, 16, 1, 1), WORLD(110, 17, 0, 1)}, {WORLD(110, 16, 1, 1), WORLD(121, 16, 1, 1)}, {WORLD(110, 16, 0, 1), WORLD(121, 16, 0, 1)}}}}},
    {"gebler", GT_NAMES_TERMS, {{0, {{FIELD(86, 100, 6, 1), FIELD(86, 111, 6, 1)}, {FIELD(86, 47, 5, 1), FIELD(86, 100, 6, 1)}, {FIELD(86, 100, 4, 1), FIELD(86, 111, 4, 1)}}}}},
    {"wels", GT_NAMES_TERMS, {{0, {{BATTLE(36, 2, 0, 1), BATTLE(36, 0, 1, 1)}, {FIELD(288, 112, 11, 1), FIELD(288, 127, 50, 1)}, {FIELD(288, 127, 44, 1), BATTLE(36, 2, 0, 1)}}}}},
    {"relic", GT_NAMES_TERMS, {{NOT_WORLD, {{WORLD(110, 32, 1, 1), WORLD(110, 33, 1, 1)}, {FIELD(635, 38, 0, 1), FIELD(635, 40, 0, 1)}, {WORLD(110, 32, 2, 1), WORLD(110, 33, 2, 1)}}}, {NOT_WORLD | OWN, {{WORLD(110, 32, 0, 2), WORLD(110, 33, 0, 2)}, {FIELD(273, 89, 6, 3), FIELD(635, 38, 0, 3)}, {WORLD(110, 32, 0, 3), WORLD(110, 33, 0, 3)}}}, {NOT_WORLD | OWN, {{FIELD(273, 256, 8, 2), FIELD(273, 26, 4, 2)}, {FIELD(273, 25, 11, 3), FIELD(273, 253, 1, 3)}, {WORLD(110, 32, 0, 3), WORLD(110, 33, 0, 3)}}}, {GT_SCOPE_WORLD | OWN, {{WORLD(110, 32, 0, 2), WORLD(110, 33, 0, 2)}, {WORLD(110, 32, 0, 2), WORLD(110, 33, 0, 2)}, {WORLD(110, 32, 0, 4), WORLD(110, 33, 0, 4)}}}}},
    {"seraph", GT_NAMES_TERMS, {{0, {{BATTLE(146, 0, 1, 1), BATTLE(146, 1, 1, 1)}, {BATTLE(146, 0, 1, 1), BATTLE(146, 1, 1, 1)}, {BATTLE(146, 0, 2, 1), BATTLE(146, 1, 2, 1)}}}}},
    {"kahal", GT_NAMES_TERMS, {{0, {{FIELD(670, 16, 12, 1), FIELD(670, 35, 12, 1)}, {FIELD(670, 16, 10, 1), FIELD(670, 35, 10, 1)}, {FIELD(670, 16, 5, 1), FIELD(670, 35, 5, 1)}}}}},
    {"gaetia", GT_NAMES_TERMS, {{0, {{FIELD(273, 207, 7, 1), FIELD(273, 14, 6, 1)}, {FIELD(273, 207, 6, 1), FIELD(273, 14, 7, 1)}, {FIELD(273, 14, 1, 1), FIELD(273, 207, 0, 1)}}}}},
    {"anonelbe", GT_NAMES_TERMS, {{0, {{FIELD(273, 59, 0, 1), FIELD(515, 32, 1, 1)}, {FIELD(515, 32, 1, 1), FIELD(273, 59, 0, 1)}, {FIELD(515, 32, 1, 1), FIELD(273, 59, 0, 1)}}}}},
    {"seibzehn", GT_NAMES_GEARS, {{0, {{MENU(2, 49, 126, 0, 1), MENU(2, 49, 127, 0, 1)}, {MENU(2, 49, 126, 0, 1), MENU(2, 49, 127, 0, 1)}, {MENU(2, 49, 126, 0, 1), MENU(2, 49, 127, 0, 1)}}}}},
    {"alkanshel", GT_NAMES_GEARS, {{0, {{BATTLE(32, 0, 0, 1), BATTLE(32, 1, 0, 1)}, {BATTLE(32, 0, 0, 3), BATTLE(32, 1, 0, 3)}, {BATTLE(32, 0, 0, 1), BATTLE(32, 1, 0, 1)}}}}},
    {"schpariel", GT_NAMES_GEARS, {{0, {{BATTLE(32, 2, 0, 1), FIELD(80, 15, 2, 1)}, {BATTLE(32, 2, 0, 1), FIELD(80, 15, 2, 1)}, {BATTLE(32, 2, 0, 1), FIELD(80, 15, 2, 1)}}}}},
    {"gungany", GT_NAMES_GEARS, {{0, {{FIELD(287, 50, 0, 1), FIELD(287, 59, 5, 1)}, {FIELD(287, 59, 5, 1)}, {FIELD_CHARS(287, 59, 3, 5)}}}}},
    {"sufal", GT_NAMES_GEARS, {{0, {{BATTLE(90, 0, 0, 1), BATTLE(90, 1, 0, 1)}, {BATTLE(90, 0, 0, 1), BATTLE(90, 1, 0, 1)}, {BATTLE(90, 0, 0, 1), BATTLE(90, 1, 0, 1)}}}}},
    {"urobolus", GT_NAMES_GEARS, {{0, {{FIELD(507, 26, 4, 1), FIELD(507, 28, 45, 1)}, {FIELD(507, 26, 4, 1), FIELD(507, 28, 35, 1)}, {FIELD(507, 26, 3, 1), FIELD(507, 28, 33, 1)}}}}},
    {"amphysvena", GT_NAMES_GEARS, {{0, {{BATTLE(42, 0, 0, 1), BATTLE(42, 1, 0, 1)}, {BATTLE(42, 0, 0, 1), BATTLE(42, 1, 0, 1)}, {BATTLE(42, 0, 0, 1), BATTLE(42, 1, 0, 1)}}}}},
    {"opiomorph", GT_NAMES_GEARS, {{0, {{BATTLE(42, 2, 0, 1)}, {BATTLE(42, 2, 0, 1)}, {BATTLE(42, 2, 0, 1)}}}}},
    {"metaron", GT_NAMES_GEARS, {{0, {{BATTLE(126, 16, 3, 1)}, {BATTLE(126, 0, 0, 1), BATTLE(126, 1, 0, 1)}, {BATTLE(126, 0, 0, 1), BATTLE(126, 1, 0, 1)}}}}},
    {"sundel", GT_NAMES_GEARS, {{0, {{BATTLE(126, 2, 0, 1), BATTLE(126, 18, 3, 1)}, {BATTLE(126, 2, 0, 1), BATTLE(126, 18, 2, 1)}, {BATTLE(126, 2, 0, 1), BATTLE(126, 18, 1, 1)}}}}},
    {"harlute", GT_NAMES_GEARS, {{0, {{BATTLE(126, 3, 0, 1), BATTLE(126, 20, 3, 1)}, {BATTLE(126, 3, 0, 1), BATTLE(126, 20, 2, 1)}, {BATTLE(126, 3, 0, 1), BATTLE(126, 20, 1, 1)}}}}},
    {"marlute", GT_NAMES_GEARS, {{0, {{BATTLE(126, 4, 0, 1), BATTLE(126, 22, 3, 1)}, {BATTLE(126, 4, 0, 1), BATTLE(126, 22, 2, 1)}, {BATTLE(126, 4, 0, 1), BATTLE(126, 22, 1, 1)}}}}},
    {"skyghene", GT_NAMES_GEARS, {{0, {{BATTLE(110, 2, 0, 1), FIELD(483, 19, 18, 1)}, {BATTLE(110, 2, 0, 1), FIELD(483, 19, 14, 1)}, {BATTLE(110, 2, 0, 1), FIELD(483, 19, 17, 1)}}}}},
    {"picotiles", GT_NAMES_GEARS, {{0, {{FIELD(695, 17, 3, 1), FIELD(695, 16, 4, 1)}, {FIELD(695, 17, 3, 1), FIELD(695, 16, 4, 1)}, {FIELD(695, 17, 0, 1), FIELD(695, 16, 2, 1)}}}}},
};
/* clang-format on */
#define TERMS ((int)(sizeof(terms) / sizeof(terms[0])))

static int formIs(const Term* t, int f) { return f == 0 || (t->forms[f].flags & (LABEL | ALIAS | OWN)) != 0; }

/* ---- the spellings, read off the discs ------------------------------------------------------- */

#define SPELLING_MAX 48
static char spelled[GT_RELEASES][TERMS][FORMS][SPELLING_MAX];
static int tried[GT_RELEASES], have[GT_RELEASES];
static unsigned spellingsId = 1;
static int disc = -1; /* the running disc's GT_RELEASE_* or -1 for unsupported text */
static const char* const releaseNames[GT_RELEASES] = {"the US release's", "the retranslated", "the Japanese release's"};

static int isUpper(unsigned c) { return (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7); }
static int isLower(unsigned c) { return (c >= 'a' && c <= 'z') || (c >= 0xDF && c <= 0xFF && c != 0xF7); }
static int isLetter(unsigned c) {
    return isUpper(c) || isLower(c) || (c >= 0x100 && c <= 0x24F) || (c >= 0x370 && c <= 0x52F);
}
static unsigned upper(unsigned c) { return (c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7) ? c - 32 : c; }

/* A spot's kind of letter (its words are runs of one): Latin 1, katakana 2, hiragana 3, kanji 4; 0 none. */
static int letterKind(unsigned c) {
    if (isLetter(c)) return 1;
    if ((c >= 0x30A1 && c <= 0x30FA) || c == 0x30FC) return 2;
    if (c >= 0x3041 && c <= 0x3096) return 3;
    if ((c >= 0x4E00 && c <= 0x9FFF) || c == 0x3005) return 4;
    return 0;
}

#define TOKENS 2048
typedef struct {
    int cp[TOKENS + 2]; /* the character (0: none: a control code, a glyph of no character), two past the end */
    int at[TOKENS + 1]; /* where it starts in the text; at[count]: the end code */
    int count;
} Tokens;
static int tokenize(const uint8_t* s, const GtNamesCodec* codec, Tokens* t, int other);

static int putUtf8(char* out, int n, int size, unsigned c) {
    int len = c < 0x80 ? 1 : c < 0x800 ? 2 : 3;
    if (n + len + 1 > size) return -1;
    if (len == 1) out[n] = (char)c;
    else if (len == 2) out[n] = (char)(0xC0 | c >> 6), out[n + 1] = (char)(0x80 | (c & 63));
    else out[n] = (char)(0xE0 | c >> 12), out[n + 1] = (char)(0x80 | ((c >> 6) & 63)), out[n + 2] = (char)(0x80 | (c & 63));
    return n + len;
}

/* The spelling at a spot of a text: its words (or characters) as UTF-8; 0 when the text has no such words, or a
 * code of no character (a control code, a new line) in them. */
static int spotSpelling(const uint8_t* text, const GtNamesCodec* codec, const GtSpot* spot, char* out, int size) {
    static Tokens t;
    if (!tokenize(text, codec, &t, 0)) return 0;
    int word = -1, from = -1, to = -1;
    if (spot->kind == GT_SPOT_PARTY) {
        from = 0;
        to = t.count;
    }
    for (int i = 0; to < 0 && i < t.count;) {
        int kind = letterKind((unsigned)t.cp[i]), j = i + 1;
        if (kind == 0) {
            i++;
            continue;
        }
        while (j < t.count && letterKind((unsigned)t.cp[j]) == kind) j++;
        word++;
        if (word == spot->word) from = i;
        if (from >= 0 && spot->chars == 0 && word == spot->word + spot->words - 1) {
            to = j;
            break;
        }
        if (from >= 0 && spot->chars > 0) {
            to = from + spot->chars;
            break;
        }
        i = j;
    }
    if (from < 0 || to < 0 || to > t.count) return 0;
    int n = 0;
    for (int i = from; i < to; i++) {
        unsigned c = (unsigned)t.cp[i];
        if (c == 0 || c == '\n' || (n = putUtf8(out, n, size, c)) < 0) return 0;
    }
    out[n] = 0;
    return n > 0;
}

/* Each spelling of a release, read off its discs once (again after gtNamesForget): the same at each of its spots. */
static void readRelease(int r) {
    if (tried[r]) return;
    tried[r] = 1;
    int read = 0, forms = 0;
    clock_t start = clock();
    for (int k = 0; k < TERMS; k++) {
        for (int f = 0; f < FORMS && formIs(&terms[k], f); f++) {
            char* to = spelled[r][k][f];
            to[0] = 0;
            if (terms[k].forms[f].flags & LABEL) continue;
            forms++;
            int agree = 1;
            for (int s = 0; s < 2 && agree; s++) {
                const GtSpot* spot = &terms[k].forms[f].at[r][s];
                if (spot->disc == 0) continue;
                GtNamesCodec codec;
                const uint8_t* text = gtNamesEntry(r, spot, &codec);
                char one[SPELLING_MAX];
                if (text == NULL || !spotSpelling(text, &codec, spot, one, sizeof one)) continue; /* not there */
                if (to[0] == 0) snprintf(to, SPELLING_MAX, "%s", one);
                else agree = strcmp(to, one) == 0;
            }
            if (!agree) to[0] = 0; /* another text at its spots: no spelling */
            read += to[0] != 0;
        }
    }
    gtNamesEntriesDone();
    have[r] = read > 0;
    spellingsId++;
    if (read > 0)
        fprintf(stderr, "gametext: names: %d of %d spellings from %s discs (%ld ms)\n", read, forms, releaseNames[r],
                (long)((clock() - start) * 1000 / CLOCKS_PER_SEC));
}

static const char* spelling(int r, int name, int form) {
    if (r < 0 || r >= GT_RELEASES || name < 0 || name >= TERMS || form < 0 || form >= FORMS) return "";
    readRelease(r);
    return spelled[r][name][form];
}

/* ---- the choices ------------------------------------------------------------------------------ */

static int choices[TERMS];                        /* GT_NAME_* */
static char custom[TERMS][GT_NAME_CUSTOM_MAX + 1]; /* the player's own spelling ("": none) */
static int loaded, active;

static void settingKey(int name, char* out, size_t size) { snprintf(out, size, "name_%s", terms[name].key); }
static void customKey(int name, char* out, size_t size) { snprintf(out, size, "name_%s_custom", terms[name].key); }

/* Only substitute spellings read from the player's discs or entered by the player. A choice identical to
 * the running release is kept for other releases, but leaves this one alone. */
static int effective(int name) {
    int c = choices[name];
    if (disc < 0 || c == GT_NAME_DISC || c == GT_NAME_RETRANSLATION || !spelling(disc, name, 0)[0]) return GT_NAME_DISC;
    if (c == GT_NAME_ORIGINAL)
        return disc != GT_RELEASE_US && spelling(GT_RELEASE_US, name, 0)[0] ? c : GT_NAME_DISC;
    if (c == GT_NAME_JAPANESE) return disc != GT_RELEASE_JP && spelling(GT_RELEASE_JP, name, 0)[0] ? c : GT_NAME_DISC;
    return c == GT_NAME_CUSTOM && custom[name][0] != 0 ? c : GT_NAME_DISC;
}

int gtPartyNameFits(const char* spelling) {
    int width = 0;
    for (const char* p = spelling; p != NULL && *p;) {
        unsigned c = gtNextUtf8(&p);
        if (c == 0x110000 || c < 0x20) return 0;
        /* The retail fonts' narrow glyphs are ASCII and halfwidth kana. */
        width += c < 0x80 || (c >= 0xFF61 && c <= 0xFF9F) ? 8 : 12;
        if (width > 72) return 0;
    }
    return 1;
}

/* A spelling as kept: one line (up to a control character), no spaces at its ends, at most GT_NAME_CUSTOM_MAX
 * bytes and never half a UTF-8 character. */
static void cleanSpelling(const char* in, char out[GT_NAME_CUSTOM_MAX + 1]) {
    size_t n = 0;
    while (in != NULL && *in == ' ') in++;
    while (in != NULL && in[n] != 0 && (unsigned char)in[n] >= 0x20 && in[n] != 0x7F) n++;
    if (n > GT_NAME_CUSTOM_MAX) n = GT_NAME_CUSTOM_MAX;
    while (n > 0) {
        if (in[n - 1] == ' ') {
            n--;
            continue;
        }
        size_t start = n - 1;
        while (start > 0 && ((unsigned char)in[start] & 0xC0) == 0x80) start--;
        unsigned char lead = (unsigned char)in[start];
        size_t width = (lead & 0xE0) == 0xC0 ? 2 : (lead & 0xF0) == 0xE0 ? 3 : (lead & 0xF8) == 0xF0 ? 4 : 1;
        if (n - start >= width) break;
        n = start;
    }
    memcpy(out, in != NULL ? in : "", n);
    out[n] = 0;
}

static void recount(void) {
    active = 0;
    for (int i = 0; i < TERMS && !active; i++) active |= effective(i) != GT_NAME_DISC;
}

static void load(void) {
    if (loaded) return;
    loaded = 1;
    for (int i = 0; i < TERMS; i++) {
        char key[40], comment[256];
        settingKey(i, key, sizeof key);
        snprintf(comment, sizeof comment,
                 "%s: 0 as the disc spells it (default), 1 as the original English release does, "
                 "3 as the Japanese release does, 4 %s_custom",
                 key, key);
        settingsDescribe(key, comment);
        int v = settingsInt(key, GT_NAME_DISC);
        choices[i] = v > GT_NAME_DISC && v < GT_NAME_CHOICES ? v : GT_NAME_DISC;
        customKey(i, key, sizeof key);
        snprintf(comment, sizeof comment, "%s: the player's own spelling, which name_%s=4 puts in place of the disc's",
                 key, terms[i].key);
        settingsDescribe(key, comment);
        cleanSpelling(settingsGet(key), custom[i]);
        if (terms[i].group == GT_NAMES_PARTY && !gtPartyNameFits(custom[i])) custom[i][0] = 0;
    }
    recount();
}

int gtNamesCount(void) { return TERMS; }
const char* gtNameKey(int name) { return name >= 0 && name < TERMS ? terms[name].key : ""; }
int gtNameGroup(int name) { return name >= 0 && name < TERMS ? terms[name].group : 0; }

const char* gtPartyName(int member) {
    /* The second versions of two party members keep the same spelling. */
    if (member == 9) member = 2;
    if (member == 10) member = 6;
    if (member < 0 || member >= GT_PARTY_MEMBERS || !gtNamesActive()) return "";
    for (int i = 0; i < TERMS; i++) {
        if (terms[i].group != GT_NAMES_PARTY || terms[i].forms[0].at[0][0].entry != member) continue;
        int choice = effective(i);
        if (choice == GT_NAME_DISC) return "";
        return choice == GT_NAME_CUSTOM ? custom[i] : gtNameSpelling(i, choice);
    }
    return "";
}

const GtSpot* gtNameSpot(int name, int form, int release, int k) {
    if (name < 0 || name >= TERMS || form < 0 || form >= FORMS || !formIs(&terms[name], form) || release < 0 ||
        release >= GT_RELEASES || k < 0 || k > 1)
        return NULL;
    const GtSpot* s = &terms[name].forms[form].at[release][k];
    return s->disc != 0 ? s : NULL;
}

const char* gtNameSpelling(int name, int which) {
    switch (which) {
    case GT_NAME_DISC: return disc >= 0 ? spelling(disc, name, 0) : "";
    case GT_NAME_ORIGINAL: return disc != GT_RELEASE_US ? spelling(GT_RELEASE_US, name, 0) : "";
    case GT_NAME_RETRANSLATION: return disc == GT_RELEASE_RETRANSLATED ? spelling(disc, name, 0) : "";
    case GT_NAME_JAPANESE: return disc != GT_RELEASE_JP ? spelling(GT_RELEASE_JP, name, 0) : "";
    default: return "";
    }
}

void gtNameLabel(int name, char* out, size_t size) {
    const char *d = gtNameSpelling(name, GT_NAME_DISC), *o = gtNameSpelling(name, GT_NAME_ORIGINAL);
    if (d[0] && o[0] && strcmp(d, o) != 0) snprintf(out, size, "%s / %s", o, d);
    else snprintf(out, size, "%s", d[0] ? d : o);
}

int gtNamesOffered(int choice) {
    if (disc < 0) return 0;
    switch (choice) {
    case GT_NAME_DISC:
    case GT_NAME_CUSTOM: return 1;
    case GT_NAME_ORIGINAL: return disc != GT_RELEASE_US && (readRelease(GT_RELEASE_US), have[GT_RELEASE_US]);
    case GT_NAME_JAPANESE: return disc != GT_RELEASE_JP && (readRelease(GT_RELEASE_JP), have[GT_RELEASE_JP]);
    default: return 0;
    }
}

unsigned gtNamesSpellingsId(void) { return spellingsId * 4u + (unsigned)(disc + 1); }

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
    recount();
    settingsSave();
    gameTextNamesChanged();
}

void gtNamesSetDisc(int release) {
    load();
    if (release < GT_RELEASE_US || release >= GT_RELEASES) release = -1;
    if (release == disc) return;
    disc = release;
    recount();
    gameTextNamesChanged();
}

int gtNamesDisc(void) { return disc; }

void gtNamesForget(void) {
    for (int r = 0; r < GT_RELEASES; r++) tried[r] = have[r] = 0;
    spellingsId++;
    if (!loaded) return;
    recount();
    gameTextNamesChanged();
}

void gtNameSetChoice(int name, int choice) {
    load();
    if (name < 0 || name >= TERMS || choice < 0 || choice >= GT_NAME_CHOICES || choices[name] == choice) return;
    setChoice(name, choice);
    changed();
}

const char* gtNameCustom(int name) {
    load();
    return name >= 0 && name < TERMS ? custom[name] : "";
}

void gtNameSetCustom(int name, const char* spelling) {
    load();
    if (name < 0 || name >= TERMS) return;
    char clean[GT_NAME_CUSTOM_MAX + 1], key[48];
    cleanSpelling(spelling, clean);
    if (terms[name].group == GT_NAMES_PARTY && !gtPartyNameFits(clean)) return;
    if (strcmp(clean, custom[name]) == 0) return;
    memcpy(custom[name], clean, sizeof clean);
    customKey(name, key, sizeof key);
    if (clean[0] == 0) settingsUnset(key);
    else settingsSet(key, clean);
    changed();
}

void gtNamesSetAll(int choice) {
    load();
    if (choice < 0 || choice >= GT_NAME_PRESETS) return;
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

int gtNamesChosen(void) {
    load();
    for (int i = 0; i < TERMS; i++) {
        if (choices[i] != GT_NAME_DISC && choices[i] != GT_NAME_RETRANSLATION) return 1;
    }
    return 0;
}

unsigned gtNamesId(void) {
    load();
    /* Resolving a choice can read a release and advance the spelling generation. */
    int resolved[TERMS];
    for (int i = 0; i < TERMS; i++) resolved[i] = effective(i);
    unsigned h = (2166136261u ^ gtNamesSpellingsId()) * 16777619u;
    for (int i = 0; i < TERMS; i++) {
        int c = resolved[i];
        h = (h ^ (unsigned)c) * 16777619u;
        for (const char* p = c == GT_NAME_CUSTOM ? custom[i] : ""; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u;
    }
    return h;
}

/* ---- the text --------------------------------------------------------------------------------- */

/* A text's characters as the font says, up to its end code: 0 when it holds a glyph the font does not know, or an
 * escape the printer never gets past (what follows it cannot be told). */
static int tokenize(const uint8_t* s, const GtNamesCodec* codec, Tokens* t, int other) {
    int at = 0;
    t->count = 0;
    while (s[at] != 0) {
        if (t->count == TOKENS) return 0;
        int c = s[at], length = 1, cp = 0;
        if (c == 0x0F) length = gtEscapeLength(s[at + 1]);
        else if (c == 0x01) cp = '\n';
        else if (c < 0x10) length = 1;
        else if (c == 0xFF && s[at + 1] == 0xFF) length = 2;           /* the crossed box */
        else if (!other && c == 0xFF && s[at + 1] >= 0xC0) length = 3; /* an opaque pack or image glyph */
        else if ((cp = codec->decode(codec->ctx, s + at, &length)) < 0 || length < 1) return 0;
        if (length == 0) return 0; /* the unknown escape: the walk would stay on it */
        t->cp[t->count] = cp;
        t->at[t->count++] = at;
        at += length;
    }
    t->at[t->count] = at;
    t->cp[t->count] = t->cp[t->count + 1] = 0;
    return 1;
}

/* How many tokens from i the spelling takes (its own capitals: caps), or 0. */
static int match(const Tokens* t, int i, const char* spelling, int caps, int prefix) {
    int n = 0;
    unsigned last = 0;
    for (const char* p = spelling; *p;) {
        unsigned want = gtNextUtf8(&p);
        if (caps) want = upper(want);
        if (i + n >= t->count || (unsigned)t->cp[i + n] != want) return 0;
        last = want;
        n++;
    }
    unsigned next = (unsigned)t->cp[i + n], after = (unsigned)t->cp[i + n + 1];
    if (isLetter(last)) {
        int plural = next == (caps ? 'S' : 's') && !isLetter(after);
        if (isLetter(next) && !plural && (caps || !isUpper(next))) return 0;
    } else {
        /* A FIELD_CHARS spot names the leading part of a compound explicitly. Other spellings must
         * finish the run. A lone kanji has ordinary meanings too: accept it alone or in quotes. */
        int kind = letterKind(last);
        if (!prefix && kind && letterKind(next) == kind) return 0;
        if (kind == 4 && n == 1 && t->count > 1) {
            int prev = i ? t->cp[i - 1] : 0;
            if (!((prev == 0x201C && next == 0x201D) || (prev == 0x300C && next == 0x300D) ||
                  (prev == 0x300E && next == 0x300F))) return 0;
        }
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
    const int other = (scope & GT_SCOPE_OTHER) != 0;
    if (!gtNamesActive() || text == NULL || codec == NULL || !tokenize(text, codec, &t, other)) return 0;
    const int source = other ? (disc == GT_RELEASE_JP ? GT_RELEASE_US : GT_RELEASE_JP) : disc;
    const int retranslated = source == GT_RELEASE_RETRANSLATED;
    const int quote = source == GT_RELEASE_JP ? 0x300C : '"';
    int used = 0, changes = 0;
    for (int i = 0; i < t.count;) {
        const char* to = NULL;
        int best = 0, bestCaps = 0;
        int kind = letterKind((unsigned)t.cp[i]);
        if ((kind == 1 || (source == GT_RELEASE_JP && kind != 0)) &&
            (i == 0 || letterKind((unsigned)t.cp[i - 1]) != kind)) {
            for (int k = 0; k < TERMS; k++) {
                int choice = effective(k);
                if (choice == GT_NAME_DISC || (choice == GT_NAME_ORIGINAL && source == GT_RELEASE_US) ||
                    (choice == GT_NAME_JAPANESE && source == GT_RELEASE_JP)) continue;
                for (int f = 0; f < FORMS && formIs(&terms[k], f); f++) {
                    const Form* form = &terms[k].forms[f];
                    if ((form->flags & 0xFF) != 0 && !(form->flags & scope)) continue;
                    if (choice == GT_NAME_CUSTOM && (form->flags & OWN)) continue;
                    /* A label uses the primary form. Match the line break and quote but leave them in
                     * the source's own encoding, including the Japanese opening bracket. */
                    const int label = (form->flags & LABEL) != 0;
                    const int variant = label ? 0 : f;
                    const char* target = choice == GT_NAME_ORIGINAL   ? spelling(GT_RELEASE_US, k, variant)
                                         : choice == GT_NAME_JAPANESE ? spelling(GT_RELEASE_JP, k, variant)
                                                                      : custom[k];
                    if (!target[0]) continue;
                    /* A retranslated disc also keeps some original spellings. */
                    int skip = (retranslated && (form->flags & ONEWAY)) ||
                               (source == GT_RELEASE_JP && (form->flags & JP_LABEL_ONLY));
                    const char* froms[2] = {
                        skip ? NULL : spelling(source, k, variant),
                        retranslated && choice != GT_NAME_ORIGINAL ? spelling(GT_RELEASE_US, k, variant) : NULL,
                    };
                    for (int w = 0; w < 2; w++) {
                        const char* from = froms[w];
                        if (from == NULL || from[0] == 0) continue;
                        for (int caps = 0; caps < 2; caps++) {
                            if (caps && (kind != 1 || strlen(from) < CAPS_MIN)) break;
                            int n = match(&t, i, from, caps, form->at[source][0].chars != 0);
                            if (label && (t.cp[i + n] != '\n' || t.cp[i + n + 1] != quote)) continue;
                            if (n > best) {
                                best = n;
                                bestCaps = caps;
                                to = target;
                            }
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
            unsigned c = gtNextUtf8(&p);
            if (c == 0x110000) return 0; /* not valid UTF-8 (a custom spelling): the disc's text */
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
