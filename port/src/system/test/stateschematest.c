/* The JSON reader (json.h) and the state schema in C (stateschema.h).
 *
 *   stateschematest              the checks
 *   stateschematest SCHEMA [BIAS]  a build's schema's indexes, one per line, as
 *                                tools/test_stateschema_c.py prints the same
 *                                from tools/statecanon.py's Schema to compare;
 *                                BIAS (hex): the schema rebased by it */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "../json.h"
#include "../statecodec.h"
#include "../stateschema.h"

static int failures;

static void check(int ok, const char* what) {
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static void jsonChecks(void) {
    char err[200];
    const char* text = "{\"a\": [1, -2, 3.5, true, false, null], \"s\": \"x\\\"y\\\\z\\n\\u00e9\\ud83d\\ude00\", "
                       "\"o\": {\"k\": {}, \"l\": []}, \"big\": 9007199254740993, \"neg\": -9223372036854775808}";
    JsonDoc* d = jsonParse(text, strlen(text), err, sizeof err);
    check(d != NULL, "a document parses");
    if (!d) return;
    JsonRef root = jsonRoot(d);
    check(jsonType(d, root) == JSON_OBJECT && jsonCount(d, root) == 5, "the root object's entries");
    JsonRef a = jsonGet(d, root, "a");
    check(jsonCount(d, a) == 6, "an array's entries");
    JsonRef e = jsonFirst(d, a);
    check(jsonType(d, e) == JSON_INT && jsonInt(d, e) == 1, "an integer");
    e = jsonNext(d, e);
    check(jsonInt(d, e) == -2, "a negative integer");
    e = jsonNext(d, e);
    check(jsonType(d, e) == JSON_REAL && jsonReal(d, e) == 3.5, "a real");
    e = jsonNext(d, e);
    check(jsonType(d, e) == JSON_TRUE, "true");
    e = jsonNext(d, e);
    check(jsonType(d, e) == JSON_FALSE, "false");
    e = jsonNext(d, e);
    check(jsonType(d, e) == JSON_NULL && jsonNext(d, e) == JSON_NONE, "null, the last");
    check(strcmp(jsonString(d, jsonGet(d, root, "s")), "x\"y\\z\n\xc3\xa9\xf0\x9f\x98\x80") == 0,
          "escapes and \\u sequences (a surrogate pair too) as UTF-8");
    JsonRef o = jsonGet(d, root, "o");
    check(jsonCount(d, jsonGet(d, o, "k")) == 0 && jsonFirst(d, jsonGet(d, o, "l")) == JSON_NONE, "empty containers");
    check(jsonNext(d, jsonGet(d, o, "l")) == JSON_NONE, "a nested object's last entry");
    check(jsonGet(d, root, "o") != JSON_NONE && strcmp(jsonKey(d, jsonGet(d, root, "big")), "big") == 0, "keys");
    check(jsonInt(d, jsonGet(d, root, "big")) == 9007199254740993LL, "integers exactly (past 2^53)");
    check(jsonInt(d, jsonGet(d, root, "neg")) == INT64_MIN, "the smallest integer");
    check(jsonGet(d, root, "missing") == JSON_NONE, "an absent key");
    jsonFree(d);

    /* "a\x01" "b": split so the hex escape stops at 01 (a raw control character in a string) */
    const char* bad[] = {"{\"a\" 1}", "[1, 2", "\"abc", "{\"a\": tru}", "[1] 2", "{\"a\": \"\\q\"}", "[18446744073709551616]",
                         "[\"a\x01" "b\"]", "[\"\\u12\"]", "[\"\\u12zz\"]", "[1,]", "{\"a\":1,}"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        JsonDoc* b = jsonParse(bad[i], strlen(bad[i]), err, sizeof err);
        char what[100];
        snprintf(what, sizeof what, "refused: %s", bad[i]);
        check(b == NULL && strstr(err, "at byte") != NULL, what);
        jsonFree(b);
    }
    /* the root is depth 0 and the reader refuses depth > 256: 257 nested arrays parse, 258 do not */
    char nested[2 * 258 + 1];
    for (int levels = 257; levels <= 258; levels++) {
        for (int i = 0; i < levels; i++) {
            nested[i] = '[';
            nested[levels + i] = ']';
        }
        nested[2 * levels] = 0;
        JsonDoc* b = jsonParse(nested, strlen(nested), err, sizeof err);
        if (levels == 257) {
            check(b != NULL, "257 nested arrays parse");
        } else {
            check(b == NULL && strstr(err, "at byte") != NULL, "258 nested arrays refused");
        }
        jsonFree(b);
    }
    /* a lone surrogate, high or low, decodes as U+FFFD */
    const char* lone[] = {"[\"\\ud800x\"]", "[\"\\udc00\"]"};
    const char* loneText[] = {"\xef\xbf\xbdx", "\xef\xbf\xbd"};
    for (size_t i = 0; i < sizeof lone / sizeof lone[0]; i++) {
        JsonDoc* b = jsonParse(lone[i], strlen(lone[i]), err, sizeof err);
        char what[100];
        snprintf(what, sizeof what, "a lone surrogate as U+FFFD: %s", lone[i]);
        check(b != NULL && strcmp(jsonString(b, jsonFirst(b, jsonRoot(b))), loneText[i]) == 0, what);
        jsonFree(b);
    }
    const char* badNumber[] = {"[1.2.3]", "[1.5-3]", "[1e]", "[1-2]"};
    for (size_t i = 0; i < sizeof badNumber / sizeof badNumber[0]; i++) {
        JsonDoc* b = jsonParse(badNumber[i], strlen(badNumber[i]), err, sizeof err);
        char what[100];
        snprintf(what, sizeof what, "refused as a bad number: %s", badNumber[i]);
        check(b == NULL && strstr(err, "bad number") != NULL && strstr(err, "at byte") != NULL, what);
        jsonFree(b);
    }
    const char* reals = "[1e5, 1.5e-3, -0.25, 2E+10]";
    const double realValues[] = {1e5, 1.5e-3, -0.25, 2E+10};
    JsonDoc* r = jsonParse(reals, strlen(reals), err, sizeof err);
    check(r != NULL, "well-formed reals parse");
    if (r) {
        JsonRef e = jsonFirst(r, jsonRoot(r));
        for (size_t i = 0; i < sizeof realValues / sizeof realValues[0]; i++, e = jsonNext(r, e)) {
            char what[100];
            snprintf(what, sizeof what, "a well-formed real: %g", realValues[i]);
            check(jsonType(r, e) == JSON_REAL && jsonReal(r, e) == realValues[i], what);
        }
        jsonFree(r);
    }
    const char* farReals = "[1e300, -1e300, 1e999, 2.9]";
    const int64_t farInts[] = {INT64_MAX, INT64_MIN, INT64_MAX, 2};
    JsonDoc* f = jsonParse(farReals, strlen(farReals), err, sizeof err);
    check(f != NULL, "reals past int64's range parse");
    if (f) {
        JsonRef e = jsonFirst(f, jsonRoot(f));
        for (size_t i = 0; i < sizeof farInts / sizeof farInts[0]; i++, e = jsonNext(f, e)) {
            char what[100];
            snprintf(what, sizeof what, "a real as an integer, clamped to int64: element %zu", i);
            check(jsonInt(f, e) == farInts[i], what);
        }
        jsonFree(f);
    }
}

static const char* SCHEMA =
    "{\"version\": \"us\", \"exe\": \"x\", \"signatures\": 1,"
    " \"types\": {\"10\": {\"k\": \"struct\", \"size\": 8, \"name\": \"Pair\", \"owner\": \"game\", \"fields\": ["
    "    {\"name\": \"m0_a\", \"off\": 0, \"type\": \"20\", \"retail\": 0},"
    "    {\"name\": \"m4_b\", \"off\": 4, \"type\": \"20\", \"retail\": 4, \"bits\": 3, \"bit\": 33}]},"
    "  \"20\": {\"k\": \"int\", \"size\": 4, \"signed\": true, \"name\": \"s32\"},"
    "  \"30\": {\"k\": \"arr\", \"of\": \"30.d0\", \"n\": 2, \"size\": 16},"
    "  \"30.d0\": {\"k\": \"arr\", \"of\": \"40\", \"n\": 1, \"size\": 8},"
    "  \"40\": {\"k\": \"scratch\", \"size\": 8, \"name\": \"scratch64\"},"
    "  \"50\": {\"k\": \"ptr\", \"size\": 8, \"fn\": true, \"sig\": \"v(ps:Pair;)\"},"
    "  \"60\": {\"k\": \"int\", \"size\": 8, \"name\": \"OTag\"},"
    "  \"70\": {\"k\": \"int\", \"size\": 8, \"name\": \"uptr\"},"
    "  \"80\": {\"k\": \"int\", \"size\": 8, \"name\": \"unsigned long long\"}},"
    " \"type_names\": {\"Pair\": \"10\", \"PairAlias\": \"10\", \"s32\": \"20\", \"gone\": \"99\"},"
    " \"variables\": ["
    "  {\"name\": \"small\", \"addr\": 4096, \"size\": 4, \"module\": \"main\", \"section\": \"bss\", \"retail\": 2147483648, \"platform\": null, \"tid\": \"20\"},"
    "  {\"name\": \"large\", \"addr\": 4096, \"size\": 8, \"module\": \"main\", \"section\": \"bss\", \"retail\": 2147483648, \"platform\": null, \"tid\": \"10\"},"
    "  {\"name\": \"alias\", \"addr\": 8192, \"size\": 8, \"module\": \"main\", \"section\": \"data\", \"retail\": 2147483648, \"platform\": null, \"tid\": \"10\"},"
    "  {\"name\": \"pcOnly\", \"addr\": 12288, \"size\": 4, \"module\": \"field\", \"section\": \"bss\", \"retail\": null, \"platform\": null, \"tid\": \"20\"},"
    "  {\"name\": \"hw\", \"addr\": 16384, \"size\": 16, \"module\": null, \"section\": null, \"retail\": null, \"platform\": \"system/hw.c\", \"tid\": \"30\"},"
    "  {\"name\": \"untyped\", \"addr\": 20480, \"size\": 4, \"module\": null, \"section\": null, \"retail\": null, \"platform\": \"x.c\", \"tid\": null}],"
    " \"functions\": [{\"name\": \"tick\", \"addr\": 65536, \"side\": \"game\", \"retail\": 2147491840, \"sig\": \"v(ps:Pair;)\"},"
    "  {\"name\": \"helper\", \"addr\": 65600, \"side\": \"port\", \"retail\": null},"
    "  {\"name\": \"zero_fn\", \"addr\": 0, \"side\": \"port\", \"retail\": null}],"
    " \"symbols\": [[\"tick\", 65536, 32, \"T\"], [\"tick_alias\", 65536, 32, \"t\"], [\"folded_b\", 65700, 8, \"t\"],"
    "  [\"folded_a\", 65700, 8, \"t\"], [\"table\", 131072, 64, \"R\"], [\".LC1\", 131200, 4, \"r\"], [\"xgsrc_main_0\", 131300, 8, \"r\"],"
    "  [\"zero_symbol\", 0, 4, \"D\"]],"
    " \"symbol_sigs\": {\"folded_b\": \"i4(i2)\", \"tick_alias\": \"v()\"},"
    " \"ro\": [[131072, 135168, 4096]],"
    " \"sections\": {\"main.data\": [8192, 9000]}, \"regions\": {\"heapArena\": [1048576, 2097152]},"
    " \"parts\": {\"hw\": \"system/hw.c\", \"speed\": \"system/battlespeed.c\"},"
    " \"part_more\": {\"speed\": [\"system/fieldspeed.c\", 7, \"system/other.c\"], \"hw\": \"system/no.c\"},"
    " \"heap_types\": {\"479b06ef\": {\"name\": \"Pair\", \"spec\": {\"tid\": \"10\"}},"
    "  \"00000002\": {\"name\": \"PC_PRIMS\", \"spec\": \"prims\"}, \"00000003\": {\"name\": \"Pair[1]\", \"spec\": {\"tid\": \"10\", \"one\": true}},"
    "  \"2a8dc9ca\": {\"name\": \"uptr\", \"spec\": null}, \"00000004\": {\"name\": \"sptr\", \"spec\": null},"
    "  \"00000005\": {\"name\": \"OTag\", \"spec\": null}, \"00000006\": {\"name\": \"u64\", \"spec\": null}},"
    " \"counted\": {\"10\": {\"name\": \"Pair\", \"array\": \"m4_b\", \"count\": \"m0_a\", \"extra\": 1}},"
    " \"unions\": {\"10\": {\"name\": \"Pair\", \"member\": \"m4_b\", \"selector\": \"m0_a\", \"views\": [\"x\", \"y\"]}}}";

static void heapKeyChecks(void) {
    const char* valid = "{\"heap_types\": {\"00000002\": {\"name\": \"PC_PRIMS\", \"spec\": \"prims\"}}}";
    char err[200];
    StateSchema* s = stateSchemaParse(valid, strlen(valid), err, sizeof err);
    const StHeapType* h = s ? stateSchemaHeapType(s, 2) : NULL;
    check(h && h->name && strcmp(h->name, "PC_PRIMS") == 0 && h->spec == ST_SPEC_PRIMS,
          "a zero-padded heap key resolves its entry");
    stateSchemaFree(s);

    static const char* const badKeys[] = {"100000002", "00000002junk", "", "+2", "-2", "0x2", " 2", "2 "};
    for (size_t i = 0; i < sizeof badKeys / sizeof badKeys[0]; i++) {
        char variant[200];
        snprintf(variant, sizeof variant, "%.*s, \"%s\": {\"spec\": \"ptrs\"}}}",
                 (int)strlen(valid) - 2, valid, badKeys[i]);
        s = stateSchemaParse(variant, strlen(variant), err, sizeof err);
        char diagnostic[80];
        snprintf(diagnostic, sizeof diagnostic, "heap_types key '%s'", badKeys[i]);
        check(s == NULL && strstr(err, diagnostic), diagnostic);
        stateSchemaFree(s);
    }
}

static void unnamedTypeNameChecks(void) {
    static const char schema[] =
        "{\"types\": {\"10\": {\"k\": \"int\", \"size\": 4}},"
        " \"type_names\": {\"ZAlias\": \"10\", \"AAlias\": \"10\"}}";
    char err[200];
    StateSchema* s = stateSchemaParse(schema, sizeof schema - 1, err, sizeof err);
    check(s != NULL, "a schema with an unnamed type and two aliases parses");
    if (!s) {
        printf("  %s\n", err);
        return;
    }
    int32_t z = stateSchemaTypeNamed(s, "ZAlias");
    int32_t a = stateSchemaTypeNamed(s, "AAlias");
    check(z == a && stateSchemaTypeAt(s, a) != NULL, "both aliases resolve to the same valid type");
    const char* name = stateSchemaTidName(s, a);
    check(name && strcmp(name, "AAlias") == 0, "an unnamed type uses the alphabetically first alias as its stable name");
    if (!name || strcmp(name, "AAlias") != 0)
        printf("  stable name: %s\n", name ? name : "(none)");
    stateSchemaFree(s);
}

static void longVarKeyChecks(void) {
    static const char schema[] =
        "{\"types\": {\"20\": {\"k\": \"int\", \"size\": 4}}, \"variables\": ["
        " {\"name\": \"%s\", \"addr\": 4096, \"size\": 4, \"platform\": \"hw.c\", \"tid\": \"20\"},"
        " {\"name\": \"%s\", \"addr\": 8192, \"size\": 4, \"platform\": \"hw.c\", \"tid\": \"20\"}]}";
    enum { PREFIX = 512 };
    char names[3][PREFIX + 2], ids[3][sizeof "pc:hw.c:" + PREFIX + 1];
    for (int i = 0; i < 3; i++) {
        memset(names[i], 'x', PREFIX);
        names[i][PREFIX] = "abc"[i];
        names[i][PREFIX + 1] = '\0';
        snprintf(ids[i], sizeof ids[i], "pc:hw.c:%s", names[i]);
    }
    char json[sizeof schema + 2 * sizeof names[0]], err[200];
    snprintf(json, sizeof json, schema, names[0], names[1]);
    StateSchema* s = stateSchemaParse(json, strlen(json), err, sizeof err);
    check(s != NULL, "a schema with long platform variable names parses");
    if (!s) {
        printf("  %s\n", err);
        return;
    }
    const StVar* a = stateSchemaVarAt(s, 0);
    const StVar* b = stateSchemaVarAt(s, 1);
    check(a && b && strcmp(a->id, b->id) != 0, "long platform variable identities are distinct");
    check(a && b && strcmp(a->id, ids[0]) == 0 && strcmp(b->id, ids[1]) == 0,
          "both platform variable identities include the complete name");
    check(stateSchemaVarById(s, ids[0]) == 0 && stateSchemaVarById(s, ids[1]) == 1,
          "both long platform variables resolve by identity");
    check(stateSchemaPlatformVar(s, "hw.c", names[0]) == 0 && stateSchemaPlatformVar(s, "hw.c", names[1]) == 1,
          "both long platform variables resolve by file and name");
    check(stateSchemaVarById(s, ids[2]) == ST_NONE && stateSchemaPlatformVar(s, "hw.c", names[2]) == ST_NONE,
          "a third suffix with the same long prefix is absent");
    stateSchemaFree(s);
}

static void schemaChecks(void) {
    char err[200];
    StateSchema* s = stateSchemaParse(SCHEMA, strlen(SCHEMA), err, sizeof err);
    check(s != NULL, "a schema parses");
    if (!s) {
        printf("  %s\n", err);
        return;
    }
    check(strcmp(stateSchemaVersion(s), "us") == 0, "its version");
    const char* notPortable = NULL;
    check(stateSchemaPortable(s, &notPortable) && notPortable && !notPortable[0], "portable when the schema does not say");
    int32_t pair = stateSchemaType(s, "10");
    const StType* t = stateSchemaTypeAt(s, pair);
    check(t && t->kind == ST_STRUCT && t->size == 8 && t->fieldCount == 2, "a struct");
    check(t && t->fields[1].bits == 3 && t->fields[1].bit == 33 && t->fields[0].retail == 0, "fields, a bitfield");
    check(t && t->fields[0].type == stateSchemaType(s, "20"), "a field's type");
    check(stateSchemaTypeAt(s, stateSchemaType(s, "50"))->fn == 1, "a function pointer");
    check(stateSchemaSignatures(s) == ST_SIG_FORMAT && strcmp(stateSchemaTypeAt(s, stateSchemaType(s, "50"))->sig,
                                                              "v(ps:Pair;)") == 0 &&
              !stateSchemaTypeAt(s, stateSchemaType(s, "30"))->sig,
          "signatures: their format, a function pointer type's");
    check(strcmp(stateSchemaFuncAtAddress(s, 65536)->sig, "v(ps:Pair;)") == 0 && !stateSchemaFuncAtAddress(s, 65600)->sig,
          "signatures: a function's, or none");
    /* statecanon sig_fits (tools/test_statecanon.py SIG_FITS: the same table) */
    static const struct {
        const char *want, *have;
        int fits;
    } fits[] = {
        {"v(ps:Pair;)", "v(ps:Pair;)", 1},   {"v(ps:Pair;)", "v(pv)", 1},         {"v(ps:Pair;,i4)", "v()", 1},
        {"v(pu1,pi2,i2)", "i4(pu4)", 1},     {"v(ps:Pair;)", "v(i4)", 0},         {"v()", "v(i4)", 0},
        {"v(i4)", "v(u1)", 1},               {"v(i4)", "v(f4)", 0},               {"v(f8)", "v(f4)", 1},
        {"v(f4)", "v(f16)", 0},              {"v(s:Pair;)", "v(s:Pair;)", 1},     {"v(s:Pair;)", "v(s:Other;)", 0},
        {"i4()", "v()", 0},                  {"i4()", "u1()", 1},                 {"pv()", "i8()", 0},
        {"pv()", "ps:Pair;()", 1},           {"v(?)", "v(i4,pi1)", 1},            {"v(?)", "i4(i4)", 1},
        {"pv(?)", "i4(i4)", 0},              {"i4(i4)", "i4(?)", 1},              {"v(?)", "v(...)", 1},
        {"i4(pi1,...)", "i4(pi1)", 1},       {"i4(pi1)", "i4(pi1,...)", 0},       {"pFv(i4)(?)", "pFv(u4)(u1)", 1},
        {"v(pFv(?))", "v(pFv(i4))", 1},      {"v(s:vector<a, b>;,x)", "v(s:vector<a, b>;)", 1},
        {"v(x)", "v(pv)", 0},                {"v(ps:Pair;)", NULL, 0},            {"(?)", "(i4)", 0},
        {"v(?", "v(?", 1},                   {"v?", "vi4", 0},                    {"v(?)x", "v(i4)x", 0},
        {"v(i4,)", "v(i4)", 0},              {"v(q)", "v()", 0},                  {"v()", "pv()", 1},
        {"v()", "s:Pair;()", 0},             {"v()", "f16()", 0},                 {"s:Pair;()", "s:Pair;(i4)", 0},
    };
    for (size_t i = 0; i < sizeof fits / sizeof fits[0]; i++) {
        char what[120];
        snprintf(what, sizeof what, "signatures: %s %s %s", fits[i].have ? fits[i].have : "(none)",
                 fits[i].fits ? "fits" : "does not fit", fits[i].want);
        check(stateSchemaSigFits(fits[i].want, fits[i].have) == fits[i].fits, what);
    }
    /* by address: a function's own, or (code known by its symbols alone) its names' */
    check(stateSchemaSigFitsAt(s, 65536, "v(ps:Pair;)") && !stateSchemaSigFitsAt(s, 65536, "v(i4)"), "signatures: a function's");
    check(!stateSchemaSigFitsAt(s, 65600, "v()"), "signatures: a function without one fits none");
    check(stateSchemaSigFitsAt(s, 65700, "i4(i4)") && !stateSchemaSigFitsAt(s, 65700, "v(pv)") &&
              strcmp(stateSchemaSymbolSig(s, "folded_b"), "i4(i2)") == 0 && !stateSchemaSymbolSig(s, "folded_a"),
          "signatures: code known by its symbols alone, by its names'");
    check(!stateSchemaSigFitsAt(s, 131072, "v()"), "signatures: no code there");
    check(stateSchemaTypeAt(s, stateSchemaType(s, "60"))->kind == ST_OTAG &&
          stateSchemaTypeAt(s, stateSchemaType(s, "70"))->kind == ST_ADDR &&
          stateSchemaTypeAt(s, stateSchemaType(s, "80"))->kind == ST_INT, "legacy MinGW integer aliases");
    check(stateSchemaTypeNamed(s, "PairAlias") == pair && stateSchemaTypeNamed(s, "gone") == ST_NONE, "type names");
    check(strcmp(stateSchemaTidName(s, pair), "Pair") == 0, "a type's own name wins as its stable name");
    check(stateSchemaVarCount(s) == 4, "variables: one per address, untyped ones left out");
    const StVar* v0 = stateSchemaVarAt(s, 0);
    check(strcmp(v0->name, "large") == 0 && strcmp(v0->id, "main:80000000") == 0, "the larger at an address, its identity");
    check(strcmp(stateSchemaVarAt(s, 1)->id, "main:80000000:alias") == 0, "an identity taken: the name added");
    check(strcmp(stateSchemaVarAt(s, 2)->id, "field:pc:pcOnly") == 0, "a PC-only game variable");
    check(strcmp(stateSchemaVarAt(s, 3)->id, "pc:system/hw.c:hw") == 0, "a platform static");
    check(stateSchemaVarById(s, "main:80000000:alias") == 1 && stateSchemaVarNamed(s, "hw") == 3, "by identity, name");
    check(stateSchemaPlatformVar(s, "system/hw.c", "hw") == 3, "by platform file and name");
    check(stateSchemaVarHolding(s, 4100) == 0 && stateSchemaVarHolding(s, 4104) == ST_NONE && stateSchemaVarHolding(s, 16399) == 3,
          "the variable holding an address");
    check(stateSchemaScratchCount(s) == 1 && stateSchemaScratch(s, 0).lo == 16384, "scratch64 through nested arrays");
    check(stateSchemaType(s, "30.d0") != ST_NONE && stateSchemaType(s, "30.d0") != stateSchemaType(s, "30"),
          "an inner dimension's own key (\"30.d0\", not 0x30)");
    char id[200];
    check(stateSchemaFnIdentity(s, 65536, id, sizeof id) && strcmp(id, "fn:80002000:tick") == 0, "a function's identity");
    check(stateSchemaFnIdentity(s, 65700, id, sizeof id) && strcmp(id, "fn:folded_a") == 0,
          "a folded body: its names sorted");
    check(!stateSchemaFnIdentity(s, 65701, id, sizeof id), "no function there");
    check(stateSchemaFnAddress(s, "fn:80002000:tick") == 65536 && stateSchemaFnAddress(s, "fn:12345678:helper") == 65600,
          "an identity's address, by name when the retail address differs");
    check(stateSchemaFnAddress(s, "fn:folded_b") == 65700 && stateSchemaFnAddress(s, "fn:nothing") == 0,
          "a symbol's address, or none");
    uint64_t at = 0;
    check(strcmp(stateSchemaSymbolBelow(s, 65710, &at), "folded_b") == 0 && at == 65700,
          "the symbol below an address (the last by name at the nearest address)");
    const StRange* c = stateSchemaNamedConstant(s, 131100);
    check(c && strcmp(c->name, "table") == 0 && !stateSchemaNamedConstant(s, 131201), "named constants (.L and xgsrc_ left out)");
    uint64_t fo = 0;
    check(stateSchemaReadOnly(s, 131080, &fo) && fo == 4104 && !stateSchemaReadOnly(s, 135168, NULL), "read-only data");
    uint64_t lo = 0, hi = 0;
    stateSchemaReadOnlyAt(s, 0, &lo, &hi, &fo);
    check(stateSchemaReadOnlyCount(s) == 1 && lo == 131072 && hi == 135168 && fo == 4096, "the read-only ranges");
    at = 0;
    check(stateSchemaSymbolFind(s, "tick_alias", &at) && at == 65536 && !stateSchemaSymbolFind(s, "nothing", &at),
          "a symbol found, or not");
    check(stateSchemaFnFind(s, "fn:12345678:helper", &at) && at == 65600 && !stateSchemaFnFind(s, "fn:nothing", &at),
          "an identity's address found, or not");
    at = UINT64_MAX;
    check(stateSchemaSymbolFind(s, "zero_symbol", &at) && at == 0, "a symbol at address zero is found");
    at = UINT64_MAX;
    check(stateSchemaFnFind(s, "fn:zero_fn", &at) && at == 0, "a function identity at address zero is found");
    check(strcmp(stateSchemaExe(s), "x") == 0, "the schema's executable");
    check(stateSchemaSection(s, "main.data").hi == 9000 && stateSchemaRegion(s, "heapArena").lo == 1048576, "sections, regions");
    check(strcmp(stateSchemaPartFile(s, "hw"), "system/hw.c") == 0 && !stateSchemaPartFile(s, "x"), "host parts");
    /* the files a part's StateIo reaches besides its own (statecanon part_more): strings in a list only */
    check(strcmp(stateSchemaPartFileAt(s, "speed", 0), "system/battlespeed.c") == 0 &&
              strcmp(stateSchemaPartFileAt(s, "speed", 1), "system/fieldspeed.c") == 0 &&
              strcmp(stateSchemaPartFileAt(s, "speed", 2), "system/other.c") == 0 &&
              !stateSchemaPartFileAt(s, "speed", 3) && !stateSchemaPartFileAt(s, "hw", 1) &&
              !stateSchemaPartFileAt(s, "x", 0),
          "a part's other files");
    const StHeapType* h = stateSchemaHeapType(s, 0x479b06ef);
    check(h && h->spec == ST_SPEC_TYPE && h->type == pair && !h->one, "a heap type");
    check(stateSchemaHeapType(s, 2)->spec == ST_SPEC_PRIMS && stateSchemaHeapType(s, 3)->one, "prims, PC_HEAP_ONE");
    check(stateSchemaHeapType(s, 0x2a8dc9ca)->spec == ST_SPEC_PTRS && stateSchemaHeapType(s, 4)->spec == ST_SPEC_PTRS,
          "legacy MinGW pointer words");
    check(stateSchemaHeapType(s, 5)->spec == ST_SPEC_OTAGS && stateSchemaHeapType(s, 6)->spec == ST_SPEC_NONE,
          "legacy MinGW ordering-table words and plain scalars");
    const StCounted* k = stateSchemaCounted(s, pair);
    check(k && strcmp(k->array, "m4_b") == 0 && k->extra == 1 && stateSchemaCountedNamed(s, "Pair") == k, "counted arrays");
    const StUnion* u = stateSchemaUnion(s, pair);
    check(u && u->viewCount == 2 && strcmp(u->views[1], "y") == 0 && stateSchemaUnionNamed(s, "Pair") == u, "union rules");
    check(stateSchemaBias(s) == 0 && strcmp(stateSchemaImageId(s), "") == 0, "no bias, no image named");
    stateSchemaFree(s);

    /* rebased by a load bias: every address plus it, modulo 2^64 (here below 0: the schema of an image
     * linked above where it runs), the file offsets as they are; the image it names */
    {
        const uint64_t bias = (uint64_t)0 - 0x800;
        size_t n = strlen(SCHEMA);
        char* text = malloc(n + 100);
        memcpy(text, SCHEMA, n - 1);
        snprintf(text + n - 1, 100, ", \"image\": {\"format\": \"elf\", \"id\": \"00112233445566778899aabbccddeeff\"}}");
        s = stateSchemaParseAt(text, strlen(text), bias, err, sizeof err);
        free(text);
        check(s != NULL, "a rebased schema parses");
        if (s) {
            uint64_t lo, hi, fo, at;
            stateSchemaReadOnlyAt(s, 0, &lo, &hi, &fo);
            check(stateSchemaBias(s) == bias && stateSchemaVarAt(s, 0)->addr == 4096 - 0x800 &&
                      stateSchemaFnAddress(s, "fn:80002000:tick") == 65536 - 0x800 && lo == 131072 - 0x800 &&
                      hi == 135168 - 0x800 && fo == 4096 && stateSchemaSection(s, "main.data").lo == 8192 - 0x800 &&
                      stateSchemaRegion(s, "heapArena").hi == 2097152 - 0x800 &&
                      stateSchemaSymbolFind(s, "table", &at) && at == 131072 - 0x800,
                  "a rebased schema's addresses (variables, functions, read-only ranges but not their file offsets, "
                  "sections, regions, symbols)");
            check(stateSchemaFnIdentity(s, 65536 - 0x800, id, sizeof id) && strcmp(id, "fn:80002000:tick") == 0 &&
                      stateSchemaVarHolding(s, 4100 - 0x800) == 0 && stateSchemaNamedConstant(s, 131100 - 0x800) != NULL,
                  "a rebased schema's indexes by address");
            check(strcmp(stateSchemaImageId(s), "00112233445566778899aabbccddeeff") == 0, "the image a schema names");
        }
        stateSchemaFree(s);
    }

    {
        const uint64_t bias = UINT64_C(0x7fffffffffffffee);
        const char* text =
            "{\"types\": {\"20\": {\"k\": \"int\", \"size\": 4}},"
            " \"variables\": [{\"name\": \"crossing\", \"addr\": 16, \"size\": 4, \"tid\": \"20\"}]}";
        s = stateSchemaParseAt(text, strlen(text), bias, err, sizeof err);
        check(s != NULL, "a schema with a variable spanning the signed address boundary parses");
        if (s) {
            check(stateSchemaVarHolding(s, 16 + bias) == 0 && stateSchemaVarHolding(s, 19 + bias) == 0 &&
                      stateSchemaVarHolding(s, 20 + bias) == ST_NONE,
                  "a rebased variable holds its first and last bytes across the signed address boundary");
        }
        stateSchemaFree(s);
    }

    {
        /* variables whose span wraps past the last address must be refused */
        const char* text =
            "{\"types\": {\"20\": {\"k\": \"int\", \"size\": 4}},"
            " \"variables\": [{\"name\": \"a\", \"addr\": -16, \"size\": 4352, \"tid\": \"20\"},"
            " {\"name\": \"b\", \"addr\": -9, \"size\": 8, \"tid\": \"20\"}]}";
        err[0] = '\0';
        s = stateSchemaParseAt(text, strlen(text), 0, err, sizeof err);
        check(s == NULL && strstr(err, "variable a") != NULL,
              "a schema with a variable wrapping across the last address is refused");
        stateSchemaFree(s);
    }

    /* the save folder's form: "XGSCHEMA", the JSON's size, the JSON packed by statePack */
    size_t len = strlen(SCHEMA);
    uint8_t* packed = malloc(statePackBound(len) + 16);
    size_t size = statePack((const uint8_t*)SCHEMA, len, packed + 16);
    uint64_t raw = len;
    memcpy(packed, "XGSCHEMA", 8);
    memcpy(packed + 8, &raw, 8);
    const char* path = "stateschematest.packed";
    FILE* f = fopen(path, "wb");
    check(f && fwrite(packed, 1, size + 16, f) == size + 16, "a packed schema written");
    if (f) fclose(f);
    s = stateSchemaLoad(path, err, sizeof err);
    check(s && stateSchemaVarCount(s) == 4, "a packed schema loads");
    stateSchemaFree(s);

    const uint64_t bias = (uint64_t)0 - 0x800;
    s = stateSchemaLoadAt(path, bias, err, sizeof err);
    check(s != NULL, "a rebased packed schema loads");
    if (s) {
        check(stateSchemaBias(s) == bias, "a packed schema's load bias");
        check(stateSchemaFnAddress(s, "fn:80002000:tick") == 65536 + bias, "a packed schema's rebased function address");
        uint64_t lo = 0, hi = 0, fo = 0;
        if (stateSchemaReadOnlyCount(s) == 1)
            stateSchemaReadOnlyAt(s, 0, &lo, &hi, &fo);
        check(lo == 131072 + bias && fo == 4096, "a packed schema's rebased read-only range and original file offset");
    }
    stateSchemaFree(s);

    const uint64_t lengthLimit = (uint64_t)1 << 32;
    memcpy(packed + 8, &lengthLimit, sizeof lengthLimit);
    f = fopen(path, "wb");
    check(f && fwrite(packed, 1, size + 16, f) == size + 16, "a packed schema declaring 2^32 bytes is written");
    if (f) fclose(f);
    err[0] = '\0';
    s = stateSchemaLoad(path, err, sizeof err);
    check(s == NULL && strstr(err, "damaged packed schema"), "a packed schema declaring 2^32 bytes is refused as damaged");
    stateSchemaFree(s);

    memcpy(packed + 8, &raw, sizeof raw);
    packed[20] ^= 0xFF;
    f = fopen(path, "wb");
    if (f) {
        fwrite(packed, 1, size + 16, f);
        fclose(f);
    }
    s = stateSchemaLoad(path, err, sizeof err);
    check(s == NULL, "a damaged packed schema is refused");
    stateSchemaFree(s);
    remove(path);
    free(packed);
    check(stateSchemaLoad("no/such/schema.json", err, sizeof err) == NULL && strstr(err, "cannot open"), "a missing file");
    const char* clang = "{\"version\": \"us\", \"portable\": false, \"portable_why\": \"compiled by clang\", \"types\": {},"
                        " \"type_names\": {}, \"variables\": [], \"functions\": [], \"symbols\": [], \"ro\": [],"
                        " \"sections\": {}, \"regions\": {}, \"parts\": {}, \"heap_types\": {}, \"counted\": {}, \"unions\": {}}";
    s = stateSchemaParse(clang, strlen(clang), err, sizeof err);
    check(s && !stateSchemaPortable(s, &notPortable) && strcmp(notPortable, "compiled by clang") == 0,
          "a schema that says its states cannot convert, and why");
    stateSchemaFree(s);
}

/* The state rules: each kind and target read as statecanon rule_target reads it, an unreadable one kept but
 * marked, the revision; a renamed game function by its retail address. */
static void ruleChecks(void) {
    static const char* const rules =
        ", \"rules\": {\"language\": 1, \"revision\": 3, \"list\": ["
        " {\"kind\": \"was\", \"rev\": 2, \"type\": \"Pair\", \"member\": \"m0_a\", \"tids\": [\"10\", \"77\"],"
        "  \"field\": \"+0\", \"old\": \"pc:first\", \"at\": \"a.c:1\"},"
        " {\"kind\": \"was\", \"rev\": 3, \"var\": \"main:pc:pcNew\", \"name\": \"pcNew\", \"old\": \"main:pc:pcOld\"},"
        " {\"kind\": \"was\", \"rev\": 2, \"typename\": \"Pair\", \"old\": \"OldPair\"},"
        " {\"kind\": \"was\", \"rev\": 2, \"tag\": \"hw.b\", \"old\": \"hw.a\"},"
        " {\"kind\": \"was\", \"rev\": 2, \"fn\": \"tick\", \"old\": \"tock\"},"
        " {\"kind\": \"values\", \"rev\": 2, \"var\": \"x\", \"map\": [[0, 5], [-1, 9223372036854775807]]},"
        " {\"kind\": \"reset\", \"rev\": 2, \"type\": \"Pair\", \"tids\": [\"10\"], \"field\": \"+4\"},"
        " {\"kind\": \"removed\", \"rev\": 2, \"vars\": [\"main:80001000\", \"main:pc:gone\"], \"value\": -4},"
        " {\"kind\": \"removed\", \"rev\": 2, \"type\": \"Pair\", \"tids\": [\"10\"], \"fields\": [\"pc:x\"], \"value\": 1},"
        " {\"kind\": \"default\", \"type\": \"Pair\", \"tids\": [\"10\"], \"field\": \"+4\", \"value\": 3},"
        " {\"kind\": \"hashes\", \"type\": \"Pair\", \"tids\": [\"10\"], \"field\": \"+0\"},"
        " {\"kind\": \"someday\", \"rev\": 2, \"var\": \"x\"},"
        " {\"kind\": \"values\", \"rev\": 2, \"var\": \"x\", \"map\": [[0, 1.5]]},"
        " {\"kind\": \"default\", \"var\": 7, \"field\": \"+4\", \"tids\": [\"10\"], \"value\": 1}]}}";
    size_t n = strlen(SCHEMA);
    char* text = malloc(n + strlen(rules) + 1);
    if (!text) {
        check(0, "memory for a schema with rules");
        return;
    }
    memcpy(text, SCHEMA, n - 1);
    strcpy(text + n - 1, rules);
    char err[200];
    StateSchema* s = stateSchemaParse(text, strlen(text), err, sizeof err);
    free(text);
    check(s != NULL, "a schema with rules parses");
    if (!s) {
        printf("  %s\n", err);
        return;
    }
    check(stateSchemaRulesLanguage(s) == 1 && stateSchemaRevision(s) == 3 && stateSchemaRuleCount(s) == 14,
          "the rules' language, the revision, the rules");
    const StRule* r = stateSchemaRuleAt(s, 0);
    check(r->readable && r->kind == ST_RULE_WAS && r->on == ST_ON_FIELD && r->rev == 2 && strcmp(r->name, "+0") == 0 &&
              strcmp(r->old, "pc:first") == 0 && r->tidCount == 2 && r->types[0] == stateSchemaType(s, "10") &&
              r->types[1] == ST_NONE && strcmp(r->at, "a.c:1") == 0,
          "a member's rename: its key, its types (one this schema has not), the old key");
    check(stateSchemaRuleAt(s, 1)->on == ST_ON_VAR && stateSchemaRuleAt(s, 2)->on == ST_ON_TYPENAME &&
              stateSchemaRuleAt(s, 3)->on == ST_ON_TAG && stateSchemaRuleAt(s, 4)->on == ST_ON_FN &&
              strcmp(stateSchemaRuleAt(s, 4)->old, "tock") == 0,
          "renames of a variable, a type, a tag, a function");
    r = stateSchemaRuleAt(s, 5);
    check(r->kind == ST_RULE_VALUES && r->mapCount == 2 && r->map[1][0] == -1 && r->map[1][1] == INT64_MAX,
          "a values rule's pairs, negative and 64-bit");
    r = stateSchemaRuleAt(s, 7);
    check(r->kind == ST_RULE_REMOVED && r->on == ST_ON_VARS && r->nameCount == 2 && r->value == -4 &&
              stateSchemaRuleAt(s, 8)->on == ST_ON_FIELDS && stateSchemaRuleAt(s, 8)->tidCount == 1,
          "removed variables (by identity) and members (by key)");
    check(stateSchemaRuleAt(s, 9)->kind == ST_RULE_DEFAULT && stateSchemaRuleAt(s, 9)->value == 3 &&
              stateSchemaRuleAt(s, 9)->rev == 0 && stateSchemaRuleAt(s, 10)->kind == ST_RULE_HASHES,
          "the properties: a default, type hashes");
    check(!stateSchemaRuleAt(s, 11)->readable && !stateSchemaRuleAt(s, 12)->readable && !stateSchemaRuleAt(s, 13)->readable,
          "unreadable: an unknown kind, a value not an integer, a default whose first target is not a string");
    uint64_t at = 0;
    check(stateSchemaFnFind(s, "fn:80002000:renamedSince", &at) && at == 65536 && !stateSchemaFnFind(s, "fn:80002001:x", &at)
              && !stateSchemaFnFind(s, "fn:8000200:x", &at),
          "a renamed game function by its retail address alone");
    stateSchemaFree(s);
    s = stateSchemaParse(SCHEMA, strlen(SCHEMA), err, sizeof err);
    check(s && stateSchemaRevision(s) == 0 && stateSchemaRuleCount(s) == 0, "a schema from before rules: revision 0");
    stateSchemaFree(s);
}

static void functionAliasChecks(void) {
    static const char schema[] =
        "{\"functions\": ["
        "{\"name\": \"tick\", \"addr\": 65536, \"retail\": 2147491840},"
        "{\"name\": \"tickAlias\", \"addr\": %d, \"retail\": 2147491840}]}";
    const char* renamed = "fn:80002000:renamedSince";
    char json[sizeof schema + 8], err[200];
    uint64_t at = 0;

    snprintf(json, sizeof json, schema, 65536);
    StateSchema* s = stateSchemaParse(json, strlen(json), err, sizeof err);
    check(s != NULL, "a schema with two function names at one host address parses");
    if (!s) {
        printf("  %s\n", err);
        return;
    }
    check(stateSchemaFnFind(s, renamed, &at) && at == 65536,
          "a renamed function resolves by retail address when aliases share a host address");
    stateSchemaFree(s);

    snprintf(json, sizeof json, schema, 65600);
    s = stateSchemaParse(json, strlen(json), err, sizeof err);
    check(s != NULL, "a schema with two host addresses at one retail address parses");
    if (!s) {
        printf("  %s\n", err);
        return;
    }
    check(stateSchemaFnFind(s, renamed, &at) == 0,
          "a renamed function fails to resolve when the retail address has distinct host addresses");
    check(stateSchemaFnFind(s, "fn:80002000:tick", &at) && at == 65536, "first function resolves by exact identity");
    check(stateSchemaFnFind(s, "fn:80002000:tickAlias", &at) && at == 65600, "second function resolves by exact identity");
    check(stateSchemaFnFind(s, "fn:tick", &at) && at == 65536, "first function resolves by name");
    check(stateSchemaFnFind(s, "fn:tickAlias", &at) && at == 65600, "second function resolves by name");
    stateSchemaFree(s);
}

/* A schema of n types, each an array of the next, down to a struct with an int. */
static StateSchema* chainOfTypes(int n, char* err, size_t errSize) {
    char* text = malloc((size_t)n * 64 + 256);
    if (!text) return NULL;
    size_t at = (size_t)sprintf(text, "{\"types\": {");
    for (int i = 0; i < n; i++) {
        at += (size_t)sprintf(text + at, "\"%d\": {\"k\": \"arr\", \"of\": \"%d\", \"n\": 1, \"size\": 4}, ", i, i + 1);
    }
    sprintf(text + at, "\"%d\": {\"k\": \"struct\", \"size\": 4, \"fields\": [{\"name\": \"m0\", \"off\": 0, \"type\": \"none\"},"
                       " {\"name\": \"m4\", \"off\": 0, \"type\": \"x\"}]}, \"x\": {\"k\": \"int\", \"size\": 4}}}",
            n);
    StateSchema* s = stateSchemaParse(text, strlen(text), err, errSize);
    free(text);
    return s;
}

/* A type that contains itself by value (through a field or an array's element) is refused, with the type named;
 * one that holds a pointer to itself still loads. Types nested by value load as deep as the converter follows
 * them on the C stack (64), and are refused past that, however long the chain. */
static void typeCycleChecks(void) {
    static const char* const cyclic[] = {
        "{\"types\": {\"10\": {\"k\": \"struct\", \"size\": 4, \"fields\": [{\"name\": \"m0\", \"off\": 0, \"type\": \"10\"}]}}}",
        "{\"types\": {\"11\": {\"k\": \"arr\", \"of\": \"12\", \"n\": 2, \"size\": 8},"
        " \"12\": {\"k\": \"struct\", \"size\": 4, \"fields\": [{\"name\": \"m0\", \"off\": 0, \"type\": \"11\"}]}}}",
        "{\"types\": {\"13\": {\"k\": \"union\", \"size\": 4, \"fields\": [{\"name\": \"m0\", \"off\": 0, \"type\": \"14\"}]},"
        " \"14\": {\"k\": \"arr\", \"of\": \"14\", \"n\": 1, \"size\": 4}}}",
    };
    static const char* const names[] = {"10", "11", "14"};
    char err[200], what[300];
    for (size_t i = 0; i < sizeof cyclic / sizeof cyclic[0]; i++) {
        err[0] = '\0';
        StateSchema* s = stateSchemaParse(cyclic[i], strlen(cyclic[i]), err, sizeof err);
        char name[40];
        snprintf(name, sizeof name, "type %s contains itself", names[i]);
        snprintf(what, sizeof what, "a schema whose type contains itself by value is refused, naming it: %s", cyclic[i]);
        check(s == NULL && strstr(err, name) != NULL, what);
        if (s == NULL && strstr(err, name) == NULL) printf("  err: %s\n", err);
        stateSchemaFree(s);
    }
    const char* self = "{\"types\": {\"20\": {\"k\": \"struct\", \"size\": 8, \"fields\": [{\"name\": \"m0\", \"off\": 0, \"type\": \"21\"},"
                       " {\"name\": \"m4\", \"off\": 4, \"type\": \"22\"}]}, \"21\": {\"k\": \"ptr\", \"size\": 4, \"to\": \"20\"},"
                       " \"22\": {\"k\": \"arr\", \"of\": \"21\", \"n\": 1, \"size\": 4}}}";
    StateSchema* s = stateSchemaParse(self, strlen(self), err, sizeof err);
    check(s != NULL, "a struct holding pointers to itself loads");
    stateSchemaFree(s);

    s = chainOfTypes(62, err, sizeof err); /* with the struct and its int: 64 */
    check(s != NULL, "types nested 64 deep load");
    if (!s) printf("  %s\n", err);
    stateSchemaFree(s);
    static const int deep[] = {63, 100000};
    for (size_t i = 0; i < sizeof deep / sizeof deep[0]; i++) {
        s = chainOfTypes(deep[i], err, sizeof err);
        check(s == NULL && strstr(err, "nested over 64 deep") != NULL, "types nested deeper are refused");
        stateSchemaFree(s);
    }
}

/* A type's size or count, or a field's offset, bit or width out of range is refused before any narrowing cast,
 * the type (and the field) named; a real past int64's range (1e300) counts as out of range. */
static void typeRangeChecks(void) {
    static const struct {
        const char* json;
        const char* named;
    } bad[] = {
        {"{\"types\": {\"10\": {\"k\": \"int\", \"size\": -1}}}", "type 10: size -1"},
        {"{\"types\": {\"11\": {\"k\": \"arr\", \"of\": \"12\", \"n\": 1e300, \"size\": 4}, \"12\": {\"k\": \"int\", \"size\": 4}}}",
         "type 11: n "},
        {"{\"types\": {\"13\": {\"k\": \"struct\", \"size\": 4, \"name\": \"S\", \"fields\": [{\"name\": \"m0\", \"off\": -4,"
         " \"type\": \"20\"}]}, \"20\": {\"k\": \"int\", \"size\": 4}}}",
         "type 13 (S) field m0: off -4"},
        {"{\"types\": {\"14\": {\"k\": \"struct\", \"size\": 4, \"fields\": [{\"name\": \"m0\", \"off\": 0, \"type\": \"20\","
         " \"bits\": 3, \"bit\": -1}]}, \"20\": {\"k\": \"int\", \"size\": 4}}}",
         "type 14 field m0: bit -1"},
        {"{\"types\": {\"15\": {\"k\": \"struct\", \"size\": 4, \"fields\": [{\"name\": \"m0\", \"off\": 0, \"type\": \"20\","
         " \"bits\": -3, \"bit\": 0}]}, \"20\": {\"k\": \"int\", \"size\": 4}}}",
         "type 15 field m0: bits -3"},
        {"{\"types\": {\"16\": {\"k\": \"struct\", \"size\": 16, \"fields\": [{\"name\": \"m0\", \"off\": 0, \"type\": \"20\","
         " \"bits\": 65, \"bit\": 0}]}, \"20\": {\"k\": \"int\", \"size\": 16}}}",
         "type 16 field m0: bits 65"},
        {"{\"types\": {\"17\": {\"k\": \"struct\", \"size\": 8, \"fields\": [{\"name\": \"m0\", \"off\": 0, \"type\": \"20\","
         " \"bits\": 4294967304, \"bit\": 0}]}, \"20\": {\"k\": \"int\", \"size\": 8}}}",
         "type 17 field m0: bits 4294967304"},
    };
    char err[200], what[400];
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        err[0] = '\0';
        StateSchema* s = stateSchemaParse(bad[i].json, strlen(bad[i].json), err, sizeof err);
        snprintf(what, sizeof what, "a schema with a value out of range is refused, naming it (%s): %s", bad[i].named,
                 bad[i].json);
        check(s == NULL && strstr(err, bad[i].named) != NULL, what);
        if (s == NULL && strstr(err, bad[i].named) == NULL) printf("  err: %s\n", err);
        stateSchemaFree(s);
    }
    /* the limits themselves still load: width 64, size and count up to the stated limit (32 MiB) */
    const char* edge = "{\"types\": {\"30\": {\"k\": \"struct\", \"size\": 8, \"fields\": [{\"name\": \"m0\", \"off\": 0,"
                       " \"type\": \"31\", \"bits\": 64, \"bit\": 0}]}, \"31\": {\"k\": \"int\", \"size\": 8},"
                       " \"32\": {\"k\": \"arr\", \"of\": \"33\", \"n\": 33554432, \"size\": 33554432},"
                       " \"33\": {\"k\": \"int\", \"size\": 1}}}";
    StateSchema* s = stateSchemaParse(edge, strlen(edge), err, sizeof err);
    check(s != NULL, "a schema at the range limits loads");
    if (!s) printf("  %s\n", err);
    stateSchemaFree(s);

    const char* over = "{\"types\": {\"32\": {\"k\": \"arr\", \"of\": \"33\", \"n\": 33554433, \"size\": 33554433},"
                       " \"33\": {\"k\": \"int\", \"size\": 1}}}";
    s = stateSchemaParse(over, strlen(over), err, sizeof err);
    check(s == NULL && strstr(err, "type 32") != NULL, "a type over 32 MiB is refused");
    stateSchemaFree(s);
}

/* What a schema may make the reader keep and search: more than several times the largest schema's is refused. */
static void sizeChecks(void) {
    static const struct {
        const char* key;
        int most;
        const char* entry; /* %d: which */
        char open, close;
    } lists[] = {
        {"variables", 65536, "{\"name\": \"v%d\", \"tid\": \"x\"}", '[', ']'},
        {"sections", 1024, "\"s%d.data\": [4096, 8192]", '{', '}'},
        {"regions", 64, "\"r%d\": [4096, 8192]", '{', '}'},
        {"ro", 4096, "[%d, 8192, 0]", '[', ']'},
        {"constants", 4096, "[%d, 8192]", '[', ']'},
        {"parts", 1024, "\"p%d\": \"system/p.c\"", '{', '}'},
    };
    char err[200], what[200];
    char* text = malloc(8 << 20);
    if (!text) {
        check(0, "memory for a long list");
        return;
    }
    for (size_t i = 0; i < sizeof lists / sizeof lists[0]; i++) {
        for (int over = 0; over < 2; over++) {
            size_t at = (size_t)sprintf(text, "{\"types\": {\"x\": {\"k\": \"int\", \"size\": 4}}, \"%s\": %c", lists[i].key,
                                        lists[i].open);
            for (int k = 0; k < lists[i].most + over; k++) {
                if (k) text[at++] = ',';
                at += (size_t)sprintf(text + at, lists[i].entry, k);
            }
            sprintf(text + at, "%c}", lists[i].close);
            err[0] = '\0';
            StateSchema* s = stateSchemaParse(text, strlen(text), err, sizeof err);
            snprintf(what, sizeof what, "%d %s: %s", lists[i].most + over, lists[i].key, over ? "refused" : "loaded");
            check(over ? s == NULL && strstr(err, lists[i].key) != NULL : s != NULL, what);
            stateSchemaFree(s);
        }
    }
    for (int over = 0; over < 2; over++) { /* a name of 4095 bytes, and one more */
        size_t at = (size_t)sprintf(text, "{\"types\": {}, \"functions\": [{\"addr\": 4096, \"name\": \"");
        memset(text + at, 'n', (size_t)(4095 + over));
        strcpy(text + at + 4095 + over, "\"}]}");
        StateSchema* s = stateSchemaParse(text, strlen(text), err, sizeof err);
        const StFunc* f = s ? stateSchemaFuncAtAddress(s, 4096) : NULL;
        check(over ? !s && strstr(err, "4095") != NULL : f && strlen(f->name) == 4095,
              over ? "a longer name: the schema refused" : "a name of 4095 bytes");
        stateSchemaFree(s);
    }
    size_t at = (size_t)sprintf(text, "{\"types\": {}, \"more\": [0");
    for (int k = 1; k < 3 << 20; k++) {
        text[at++] = ',';
        text[at++] = '0';
    }
    strcpy(text + at, "]}");
    StateSchema* s = stateSchemaParse(text, strlen(text), err, sizeof err);
    check(s != NULL, "a text of 3 million values loads");
    stateSchemaFree(s);
    free(text);
    size_t n = (5u << 20) * 2 + 8;
    text = malloc(n + 1);
    if (text) {
        text[0] = '[';
        for (size_t k = 1; k + 2 < n; k += 2) memcpy(text + k, "0,", 2);
        strcpy(text + n - 2, "0]");
        s = stateSchemaParse(text, strlen(text), err, sizeof err);
        check(s == NULL && strstr(err, "too many values") != NULL, "a text of 5 million values is refused");
        stateSchemaFree(s);
    }
    free(text);
    n = (64u << 20) + 1;
    text = malloc(n);
    if (text) {
        memset(text, ' ', n);
        memcpy(text, "{}", 2);
        s = stateSchemaParse(text, n, err, sizeof err);
        check(s == NULL && strstr(err, "too large") != NULL, "a text of over 64 MB is refused");
        stateSchemaFree(s);
    }
    free(text);
}

/* The Windows .rdata record from the Dec 10 release, followed by another mapping. */
static const char oldWindows[] = "{\"exe\":\"xenogears.exe\",\"ro\":[[5393649664,5430771296,24842240],"
                                 "[5430775808,5430776064,62000000]]}";

/* Stand in for a successful registry lookup to test the independent layout checks. */
static int publishedFixture(const char* json, size_t n) {
    (void)json;
    (void)n;
    return 1;
}

static void oldWindowsChecks(void) {
    char err[256] = "";
    StateSchema* s = stateSchemaParse(oldWindows, sizeof oldWindows - 1, err, sizeof err);
    check(!s && strstr(err, "read-only range"), "the local schema still has the 32 MiB limit");
    stateSchemaFree(s);
    uint64_t bias = 0x200000, start = UINT64_C(5393649664) + bias, end = UINT64_C(5430771296) + bias;
    uint64_t cut = start + (1u << 25), file = 24842240, off;
    s = stateSchemaParseWriterAt(oldWindows, sizeof oldWindows - 1, bias, publishedFixture, err, sizeof err);
    check(s && stateSchemaReadOnlyCount(s) == 3 && stateSchemaConstantCount(s) == 3,
          "split a published legacy writer's .rdata into two bounded mappings");
    if (s) {
        check(stateSchemaReadOnly(s, cut - 1, &off) && off == file + (cut - 1 - start) &&
              stateSchemaReadOnly(s, cut, &off) && off == file + (cut - start) && stateSchemaConstant(s, cut),
              "rebasing and splitting preserve the file offset and constant lookup at the boundary");
        check(stateSchemaReadOnly(s, end - 1, &off) && off == file + (end - 1 - start) &&
              !stateSchemaReadOnly(s, end, NULL) && stateSchemaReadOnly(s, UINT64_C(5430775808) + bias, &off) &&
              off == 62000000, "preserve the exclusive end, gap and subsequent mapping");
    }
    stateSchemaFree(s);
    s = stateSchemaParseWriterAt(oldWindows, sizeof oldWindows - 1, UINT64_C(0) - (cut - bias),
                                 publishedFixture, err, sizeof err);
    check(!s && strstr(err, "read-only range"), "refuse a published mapping that wraps when rebased");
    stateSchemaFree(s);
    static const char* const refused[] = {
        "{\"exe\":\"xenogears\",\"ro\":[[0,37121632,0]]}",
        "{\"exe\":\"xenogears.exe\",\"constants\":[],\"ro\":[[0,37121632,0]]}",
        "{\"exe\":\"xenogears.exe\",\"ro\":[[0,67108865,0]]}",
        "{\"exe\":\"xenogears.exe\",\"ro\":[[0,37121632,-1]]}",
        "{\"exe\":\"xenogears.exe\",\"ro\":[[0,37121632,0],[40000000,80000000,40000000]]}",
    };
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        err[0] = '\0';
        s = stateSchemaParseWriterAt(refused[i], strlen(refused[i]), 0, publishedFixture, err, sizeof err);
        check(!s && strstr(err, "read-only range"), refused[i]);
        stateSchemaFree(s);
    }
}

/* A variable or a range of addresses over 32 MiB long, wrapping around, or ending before it starts, is refused. */
static void spanChecks(void) {
    static const struct {
        const char* json;
        const char* named; /* NULL: it loads */
    } spans[] = {
        {"\"variables\": [{\"name\": \"v\", \"addr\": 4096, \"size\": 33554432, \"tid\": \"x\"}]", NULL},
        {"\"variables\": [{\"name\": \"v\", \"addr\": 4096, \"size\": 33554433, \"tid\": \"x\"}]", "variable v"},
        {"\"variables\": [{\"name\": \"v\", \"addr\": 4096, \"size\": -1, \"tid\": \"x\"}]", "variable v"},
        {"\"sections\": {\"a.data\": [4096, 33558528]}", NULL},
        {"\"sections\": {\"a.data\": [4096, 33558529]}", "section a.data"},
        {"\"sections\": {\"a.data\": [4096, 4095]}", "section a.data"},
        {"\"regions\": {\"r\": [4096, 33558528]}", NULL},
        {"\"regions\": {\"r\": [-4096, 9223372036854775807]}", "region r"},
        {"\"regions\": {\"r\": [4096, 0]}", "region r"},
        {"\"ro\": [[4096, 33558528, 0]]", NULL},
        {"\"ro\": [[4096, 33558529, 0]]", "read-only range"},
        {"\"ro\": [[4096, 4096, 0], [4096, 4000, 0]]", "read-only range"},
        {"\"constants\": [[4096, 33558528]]", NULL},
        {"\"constants\": [[0, 9223372036854775807]]", "range of constants"},
        {"\"constants\": [[4096, 4095]]", "range of constants"},
        {"\"ro\": [[4096, 8192, 0]], \"symbols\": [[\"big\", 4096, 33554433, \"r\"]]", "symbol big"},
    };
    char text[400], err[200], what[500];
    for (size_t i = 0; i < sizeof spans / sizeof spans[0]; i++) {
        for (int moved = 0; moved < 2; moved++) { /* (an image where the system put it moves both ends) */
            snprintf(text, sizeof text, "{\"types\": {\"x\": {\"k\": \"int\", \"size\": 4}}, %s}", spans[i].json);
            err[0] = '\0';
            StateSchema* s = stateSchemaParseAt(text, strlen(text), moved ? UINT64_C(0x7F0000000000) : 0, err, sizeof err);
            snprintf(what, sizeof what, "%s: %s", spans[i].named ? "a span that is refused, by its name" : "a span of 32 MiB loads",
                     spans[i].json);
            check(spans[i].named ? !s && strstr(err, spans[i].named) != NULL : s != NULL, what);
            stateSchemaFree(s);
        }
    }
    /* Wrapping pcSoundArena and wrapping ro symbol at bias 0 are refused. */
    const char* wrapArena = "{\"types\": {\"x\": {\"k\": \"int\", \"size\": 4}},"
                            " \"variables\": [{\"name\": \"pcSoundArena\", \"addr\": -16, \"size\": 32, \"tid\": \"x\"}]}";
    err[0] = '\0';
    StateSchema* s = stateSchemaParseAt(wrapArena, strlen(wrapArena), 0, err, sizeof err);
    check(s == NULL && strstr(err, "variable pcSoundArena") != NULL, "a wrapping pcSoundArena variable is refused");
    stateSchemaFree(s);

    const char* wrapSym = "{\"ro\": [[-32, -1, 0]], \"symbols\": [[\"wrap\", -8, 16, \"r\"]]}";
    err[0] = '\0';
    s = stateSchemaParseAt(wrapSym, strlen(wrapSym), 0, err, sizeof err);
    check(s == NULL && strstr(err, "symbol wrap") != NULL, "a wrapping read-only symbol is refused");
    stateSchemaFree(s);

    /* A load bias that rebases a non-zero address to zero is refused. */
    const char* rebased = "{\"types\": {\"x\": {\"k\": \"int\", \"size\": 4}},"
                          " \"variables\": [{\"name\": \"v\", \"addr\": 4096, \"size\": 4, \"tid\": \"x\"}]}";
    err[0] = '\0';
    s = stateSchemaParseAt(rebased, strlen(rebased), UINT64_C(0) - 4096, err, sizeof err);
    check(s == NULL && strstr(err, "bias") != NULL, "a bias that rebases a non-zero address to zero is refused");
    stateSchemaFree(s);
}

/* A counted type's rule names its type and its array, or the schema is refused. A field's PS1 offset that no struct
 * has is as none. */
static void missingWordChecks(void) {
    static const char types[] = "{\"types\": {\"n\": {\"k\": \"int\", \"size\": 4},"
                                " \"t\": {\"k\": \"struct\", \"size\": 8, \"name\": \"T\", \"fields\": ["
                                "{\"name\": \"a\", \"off\": 0, \"type\": \"n\", \"retail\": %s},"
                                "{\"name\": \"b\", \"off\": 4, \"type\": \"n\", \"retail\": 33554432}]}}%s}";
    static const struct {
        const char* more;
        int loads;
        const char* what;
    } rules[] = {{"", 1, "no rule"},
                 {", \"counted\": {\"t\": {\"name\": \"T\", \"array\": \"b\", \"count\": \"a\"}}", 1, "a counted type's rule"},
                 {", \"counted\": {\"t\": {\"name\": \"T\", \"array\": \"b\"}}", 1, "... whose count is in the array's own words"},
                 {", \"counted\": {\"t\": {\"name\": \"T\", \"count\": \"a\"}}", 0, "a counted type's rule without its array"},
                 {", \"counted\": {\"t\": {\"array\": \"b\", \"count\": \"a\"}}", 0, "... without its type's name"},
                 {", \"unions\": {\"t\": {\"name\": \"T\", \"views\": [\"a\", \"b\"]}}", 1, "a union's rule"},
                 {", \"unions\": {\"t\": {\"name\": \"T\", \"views\": [\"a\", 7]}}", 1, "... with a view that names no field: as if there were none"}};
    char text[800], err[200];
    for (size_t i = 0; i < sizeof rules / sizeof rules[0]; i++) {
        snprintf(text, sizeof text, types, "0", rules[i].more);
        StateSchema* s = stateSchemaParse(text, strlen(text), err, sizeof err);
        check((s != NULL) == rules[i].loads, rules[i].what);
        stateSchemaFree(s);
    }
    static const struct {
        const char* retail;
        int64_t is;
    } offsets[] = {{"12", 12}, {"null", ST_NO_RETAIL}, {"-1", ST_NO_RETAIL}, {"33554433", ST_NO_RETAIL}, {"9223372036854775807", ST_NO_RETAIL}};
    for (size_t i = 0; i < sizeof offsets / sizeof offsets[0]; i++) {
        snprintf(text, sizeof text, types, offsets[i].retail, "");
        StateSchema* s = stateSchemaParse(text, strlen(text), err, sizeof err);
        const StType* t = s ? stateSchemaTypeAt(s, stateSchemaType(s, "t")) : NULL;
        check(t && t->fieldCount == 2 && t->fields[0].retail == offsets[i].is && t->fields[1].retail == 1 << 25, offsets[i].retail);
        stateSchemaFree(s);
    }
}

static void hardeningChecks(void) {
    char err[200];
    /* A struct with more than 4096 fields is refused. */
    char* big = malloc(256 << 10);
    if (big) {
        size_t at = (size_t)sprintf(big, "{\"types\": {\"n\": {\"k\": \"int\", \"size\": 1}, \"s\": {\"k\": \"struct\", \"size\": 4097, \"fields\": [");
        for (int i = 0; i < 4097; i++) {
            if (i) big[at++] = ',';
            at += (size_t)sprintf(big + at, "{\"name\": \"f%d\", \"off\": %d, \"type\": \"n\"}", i, i);
        }
        strcpy(big + at, "]}}}");
        err[0] = '\0';
        StateSchema* s = stateSchemaParse(big, strlen(big), err, sizeof err);
        check(s == NULL && strstr(err, "fields") != NULL, "a struct with 4097 fields is refused");
        stateSchemaFree(s);
        free(big);
    }
    /* rules.list above its cap (16384) is refused. */
    char* rules = malloc(512 << 10);
    if (rules) {
        size_t at = (size_t)sprintf(rules, "{\"rules\": {\"language\": 1, \"revision\": 1, \"list\": [");
        for (int i = 0; i < 16385; i++) {
            if (i) rules[at++] = ',';
            at += (size_t)sprintf(rules + at, "{}");
        }
        strcpy(rules + at, "]}}");
        err[0] = '\0';
        StateSchema* s = stateSchemaParse(rules, strlen(rules), err, sizeof err);
        check(s == NULL && strstr(err, "rules") != NULL, "rules.list over 16384 entries is refused");
        stateSchemaFree(s);
        free(rules);
    }
#ifndef _WIN32
    /* stateSchemaLoadAt refuses a FIFO without blocking and refuses a symlink. */
    const char* fifo = "stateschematest.fifo";
    unlink(fifo);
    if (mkfifo(fifo, 0600) == 0) {
        err[0] = '\0';
        StateSchema* s = stateSchemaLoadAt(fifo, 0, err, sizeof err);
        check(s == NULL && err[0] != '\0', "stateSchemaLoadAt refuses a FIFO without blocking");
        stateSchemaFree(s);
        unlink(fifo);
    }
    const char* target = "stateschematest.real.json";
    const char* link = "stateschematest.link.json";
    unlink(link);
    FILE* f = fopen(target, "wb");
    if (f) {
        fputs("{}", f);
        fclose(f);
        if (symlink(target, link) == 0) {
            err[0] = '\0';
            StateSchema* s = stateSchemaLoadAt(link, 0, err, sizeof err);
            check(s == NULL && err[0] != '\0', "stateSchemaLoadAt refuses a symlink");
            stateSchemaFree(s);
            unlink(link);
        }
        unlink(target);
    }
#endif
}

static void readOnlyRecordChecks(void) {
    const char* shortRow = "{\"ro\": [[4096,4100]]}";
    char err[200] = "";
    StateSchema* s = stateSchemaParse(shortRow, strlen(shortRow), err, sizeof err);
    check(s == NULL && strstr(err, "read-only (ro) record") != NULL,
          "a read-only record without a file offset is refused with a diagnostic");
    stateSchemaFree(s);

    const char* fullRow = "{\"ro\": [[4096,4100,64]]}";
    s = stateSchemaParse(fullRow, strlen(fullRow), err, sizeof err);
    uint64_t offset = 0;
    check(s != NULL && stateSchemaReadOnly(s, 4097, &offset) && offset == 65,
          "a complete read-only record maps address 4097 to file offset 65");
    stateSchemaFree(s);
}

/* ---- the indexes of a real schema, for tools/test_stateschema_c.py ---------------------------------- */

static void dump(const char* path, uint64_t bias) {
    char err[300];
    StateSchema* s = stateSchemaLoadAt(path, bias, err, sizeof err);
    if (!s) {
        fprintf(stderr, "stateschematest: %s\n", err);
        exit(2);
    }
    printf("version %s\n", stateSchemaVersion(s));
    printf("image %s\n", stateSchemaImageId(s));
    printf("counts %d %d %d %d %d\n", stateSchemaTypeCount(s), stateSchemaVarCount(s), stateSchemaFuncCount(s),
           stateSchemaSymbolCount(s), stateSchemaScratchCount(s));
    for (int32_t i = 0; i < stateSchemaTypeCount(s); i++) {
        const char* n = stateSchemaTidName(s, i);
        if (n) printf("tidname %s %s\n", stateSchemaTypeAt(s, i)->tid, n);
    }
    for (int32_t i = 0; i < stateSchemaVarCount(s); i++) {
        const StVar* v = stateSchemaVarAt(s, i);
        printf("var %s %llu %lld %s\n", v->id, (unsigned long long)v->addr, (long long)v->size,
               v->type == ST_NONE ? "-" : stateSchemaTypeAt(s, v->type)->tid);
        /* var_at inside it, and just past its end */
        uint64_t probes[2] = {v->addr + (uint64_t)(v->size / 2), v->addr + (uint64_t)(v->size > 1 ? v->size : 1)};
        for (int p = 0; p < 2; p++) {
            int32_t at = stateSchemaVarHolding(s, probes[p]);
            printf("varat %llu %s\n", (unsigned long long)probes[p], at == ST_NONE ? "-" : stateSchemaVarAt(s, at)->id);
        }
    }
    char id[600];
    for (int32_t i = 0; i < stateSchemaSymbolCount(s); i++) {
        const StSymbol* y = stateSchemaSymbolAt(s, i);
        if (y->kind == 't' || y->kind == 'T' || y->kind == 'w' || y->kind == 'W') {
            if (stateSchemaFnIdentity(s, y->addr, id, sizeof id)) {
                printf("fnid %llu %s\n", (unsigned long long)y->addr, id);
                printf("fnaddr %s %llu\n", id, (unsigned long long)stateSchemaFnAddress(s, id));
            }
        }
        if (i % 7 == 0) {
            uint64_t at = 0;
            const char* b = stateSchemaSymbolBelow(s, y->addr + 3, &at);
            printf("below %llu %s %llu\n", (unsigned long long)(y->addr + 3), b ? b : "-", (unsigned long long)at);
            const StRange* c = stateSchemaNamedConstant(s, y->addr + 1);
            printf("const %llu %s\n", (unsigned long long)(y->addr + 1), c ? c->name : "-");
        }
    }
    /* the signatures (xg-89ft.63): each function pointer type's, the function at each function's address, and
     * whether a few functions fit a few types (stateSchemaSigFits) */
    printf("signatures %lld\n", (long long)stateSchemaSignatures(s));
    int32_t fnTypes = 0, funcCount = stateSchemaFuncCount(s);
    for (int32_t i = 0; i < stateSchemaTypeCount(s); i++) {
        const StType* t = stateSchemaTypeAt(s, i);
        if (t->kind != ST_PTR || !t->fn) continue;
        printf("sig %s %s\n", t->tid, t->sig ? t->sig : "-");
        for (int32_t k = 0; funcCount && k < 2; k++) {
            const StFunc* f = stateSchemaFuncAt(s, (int32_t)(((int64_t)fnTypes * (k ? 31 : 1) + k * 7) % funcCount));
            printf("fits %s %s %d\n", t->tid, f->id, stateSchemaSigFits(t->sig, f->sig));
        }
        fnTypes++;
    }
    int32_t textCount = 0;
    for (int32_t i = 0; i < stateSchemaSymbolCount(s); i++) {
        const StSymbol* y = stateSchemaSymbolAt(s, i);
        if (y->kind != 't' && y->kind != 'T' && y->kind != 'w' && y->kind != 'W') continue;
        const char* sig = stateSchemaSymbolSig(s, y->name);
        if (sig) printf("symsig %s %s\n", y->name, sig);
        textCount++;
    }
    fnTypes = 0;
    for (int32_t i = 0; textCount && i < stateSchemaTypeCount(s); i++) {
        const StType* t = stateSchemaTypeAt(s, i);
        if (t->kind != ST_PTR || !t->fn) continue;
        int32_t want = (int32_t)(((int64_t)fnTypes++ * 31) % textCount), k = 0;
        for (int32_t j = 0; j < stateSchemaSymbolCount(s); j++) {
            const StSymbol* y = stateSchemaSymbolAt(s, j);
            if (y->kind != 't' && y->kind != 'T' && y->kind != 'w' && y->kind != 'W') continue;
            if (k++ == want) {
                printf("fitsat %s %llu %d\n", t->tid, (unsigned long long)y->addr, stateSchemaSigFitsAt(s, y->addr, t->sig));
                break;
            }
        }
    }
    for (int32_t i = 0; i < stateSchemaFuncCount(s); i++) {
        const StFunc* f = stateSchemaFuncAt(s, i);
        const StFunc* there = stateSchemaFuncAtAddress(s, f->addr);
        printf("fnsig %llu %s\n", (unsigned long long)f->addr, there && there->sig ? there->sig : "-");
    }
    for (int32_t i = 0; i < stateSchemaFuncCount(s); i++) {
        const StFunc* f = stateSchemaFuncAt(s, i);
        printf("fnaddr %s %llu\n", f->id, (unsigned long long)stateSchemaFnAddress(s, f->id));
        if (f->retail != ST_NO_RETAIL) { /* renamed since: by its retail address alone, where one function has it */
            snprintf(id, sizeof id, "fn:%08llx:__renamed__", (unsigned long long)f->retail);
            printf("fnretail %s %llu\n", id, (unsigned long long)stateSchemaFnAddress(s, id));
        }
    }
    static const char* const kinds[] = {"was", "values", "reset", "removed", "default", "hashes"};
    static const char* const ons[] = {"field", "var", "typename", "tag", "fn", "fields", "vars"};
    printf("rules %lld %lld %d\n", (long long)stateSchemaRulesLanguage(s), (long long)stateSchemaRevision(s),
           stateSchemaRuleCount(s));
    for (int32_t i = 0; i < stateSchemaRuleCount(s); i++) {
        const StRule* r = stateSchemaRuleAt(s, i);
        if (!r->readable) {
            printf("rule %d -\n", i);
            continue;
        }
        printf("rule %d %s %s %lld %s %s", i, kinds[r->kind], ons[r->on], (long long)r->rev, r->name ? r->name : "-",
               r->old ? r->old : "-");
        for (int32_t k = 0; k < r->tidCount; k++) printf(" t=%s:%d", r->tids[k], r->types[k] != ST_NONE);
        for (int32_t k = 0; k < r->nameCount; k++) printf(" n=%s", r->names[k]);
        for (int32_t k = 0; k < r->mapCount; k++) printf(" m=%lld,%lld", (long long)r->map[k][0], (long long)r->map[k][1]);
        if (r->kind == ST_RULE_REMOVED || r->kind == ST_RULE_DEFAULT) printf(" v=%lld", (long long)r->value);
        printf("\n");
    }
    stateSchemaFree(s);
}

static void scrubBufferChecks(void) {
    static const char json[] =
        "{\"types\":{"
        " \"1\":{\"k\":\"int\",\"size\":4,\"name\":\"u32\"},"
        " \"2\":{\"k\":\"scratch\",\"size\":8,\"name\":\"scratch64\"},"
        " \"3\":{\"k\":\"arr\",\"of\":\"2\",\"n\":4,\"size\":32},"
        " \"4\":{\"k\":\"struct\",\"size\":40,\"name\":\"Thread\",\"fields\":["
        "   {\"name\":\"sp\",\"off\":0,\"type\":\"1\"},"
        "   {\"name\":\"stack\",\"off\":4,\"type\":\"3\"},"
        "   {\"name\":\"flag\",\"off\":36,\"type\":\"1\"}]},"
        " \"5\":{\"k\":\"arr\",\"of\":\"4\",\"n\":2,\"size\":80}},"
        " \"sections\":{\"battling.bss\":[4096,4184]},"
        " \"variables\":["
        "   {\"name\":\"keep\",\"addr\":4096,\"size\":4,\"module\":\"battling\",\"section\":\"bss\",\"tid\":\"1\"},"
        "   {\"name\":\"pcThreads\",\"addr\":4100,\"size\":80,\"module\":\"battling\",\"section\":\"bss\",\"tid\":\"5\"}]}";
    char err[200];
    StateSchema* s = stateSchemaParse(json, sizeof json - 1, err, sizeof err);
    check(s != NULL, "scrub schema parses");
    if (!s) return;
    uint8_t buf[88];
    memset(buf, 0xA5, sizeof buf);
    stateSchemaScrubBuffer(s, 4096, 4184, buf, sizeof buf);
    /* keep [0..3], thread 0 sp [4..7], thread 0 flag [40..43], thread 1 sp [44..47], thread 1 flag [80..83] stay 0xA5;
     * both thread stacks [8..39] and [48..79] are zeroed. */
    int keptOk = 1, zeroOk = 1;
    for (size_t i = 0; i < sizeof buf; i++) {
        int isStack = (i >= 8 && i < 40) || (i >= 48 && i < 80);
        if (isStack) {
            if (buf[i] != 0) zeroOk = 0;
        } else {
            if (buf[i] != 0xA5) keptOk = 0;
        }
    }
    check(zeroOk, "stateSchemaScrubBuffer zeroes nested ST_SCRATCH arrays");
    check(keptOk, "stateSchemaScrubBuffer preserves non-scratch fields");
    stateSchemaFree(s);
}

int main(int argc, char** argv) {
    if (argc > 1) {
        dump(argv[1], argc > 2 ? strtoull(argv[2], NULL, 16) : 0);
        return 0;
    }
    jsonChecks();
    schemaChecks();
    longVarKeyChecks();
    unnamedTypeNameChecks();
    heapKeyChecks();
    ruleChecks();
    functionAliasChecks();
    typeCycleChecks();
    sizeChecks();
    typeRangeChecks();
    spanChecks();
    oldWindowsChecks();
    missingWordChecks();
    hardeningChecks();
    readOnlyRecordChecks();
    scrubBufferChecks();
    if (failures == 0) {
        printf("stateschematest: all checks passed\n");
    }
    return failures != 0;
}
