/*
 * statefuzz: save states from elsewhere against what reads them (docs/CANONICAL_STATES.md 20), under
 * AddressSanitizer and UndefinedBehaviorSanitizer, built by tools/test_state_fuzz.py. A shared state is a file
 * somebody made: the slot list reads its header and its picture before the player has accepted it, and once
 * accepted its schema and its body are converted, whatever they hold.
 *
 *     statefuzz SEED ITERATIONS REPRO [CONTROL]   the seeds as they are, then the campaign
 *     statefuzz replay FILE...                    inputs, each through its target
 *     statefuzz seeds DIR                         the seeds as files
 *
 * An input is a letter and what its target takes:
 *   F  a state file (statefile.c): every reader of a path and of a file read whole, which must agree
 *   P  a filed schema's file: "XGSCHEMA", its size, packed
 *   S  a schema's text (stateschema.c, json.c): read, then asked all the converter asks
 *   C  a conversion (stateconvert.c): a digit (the pair of builds, pairs[]), u32 the length of the writer's
 *      schema, that text, the writer's body; the reader's schema and its own state are its own
 *   G  a conversion's result: the guard alone (stateConvertGuard) over a body
 *
 * Nothing here loads a state. Beside the sanitizers, what a conversion made is held to what the guard promises: read
 * once more it has nothing left to take out, and in the small program of stateprogram.h, whose memory this file knows
 * by itself, no word the program takes for an address names anything but its own memory, code and constants.
 *
 * The campaign changes seeds (made here and by the converter's own test) and what came of them that was still
 * accepted, with a fixed seed. Built with -DSTATEFUZZ_LIBFUZZER -fsanitize=fuzzer the same targets and the same
 * changes serve libFuzzer, for long runs led by coverage:
 *     clang ... -DSTATEFUZZ_LIBFUZZER && statefuzz seeds corpus && statefuzz-libfuzzer corpus
 *
 * Exit 0 and a "statefuzz: PASS" line when everything held. When a sanitizer stops the run, the input is written to
 * REPRO. fopen is stateFuzzOpen in every file of this build (-Dfopen=stateFuzzOpen): the file a target reads is the
 * input's bytes.
 */

#define main stateconverttest_main
#include "stateconverttest.c" /* its layouts, bodies and rules: seeds; Bytes */
#undef main

#include <sanitizer/common_interface_defs.h>
#include <sys/stat.h>

#include "stateprogram.h"
#include "../../../third_party/monocypher/monocypher-ed25519.h"

/* The readers' own files and memory (the build's -D): what a target reads, and memory that runs out. */
#undef fopen
#undef malloc
#undef calloc
#undef realloc
extern FILE* fopen(const char* path, const char* mode);
extern void* malloc(size_t n);
extern void* calloc(size_t n, size_t size);
extern void* realloc(void* p, size_t n);
FILE* stateFuzzOpen(const char* path, const char* mode);
void* stateFuzzMalloc(size_t n);
void* stateFuzzCalloc(size_t n, size_t size);
void* stateFuzzRealloc(void* p, size_t n);

/* A deliberate fault, which the checks must see (1 to 8: the driver's negative controls); 0 in a real run. */
static int theControl;

#if !defined(__SANITIZE_ADDRESS__) && !(defined(__clang__) && __has_feature(address_sanitizer))
#error "statefuzz is built with -fsanitize=address,undefined (tools/test_state_fuzz.py)"
#endif

/* ---- the input under way, for a sanitizer's report ------------------------------------------------- */

static const uint8_t* curIn;
static size_t curN;
static const char* reproPath;
static unsigned long long inputs[5], accepted[5]; /* by target */
static const char targets[] = "FPSCG";
static int saysWhy; /* replay: why an input is refused */

static void keepInput(void) {
    FILE* f = curIn && reproPath ? fopen(reproPath, "wb") : NULL;
    if (!f) return;
    fwrite(curIn, 1, curN, f);
    fclose(f);
    fprintf(stderr, "statefuzz: the input is in %s\n", reproPath);
}

static void onDeath(void) {
    fprintf(stderr, "statefuzz: stopped in an input of target %c, %zu bytes\n", curIn && curN ? curIn[0] : '-', curN);
    keepInput();
}

/* A promise that did not hold: the input kept, the run over. */
#define ALWAYS(c)                                                                  \
    do {                                                                           \
        if (!(c)) {                                                                \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);           \
            keepInput();                                                           \
            abort();                                                               \
        }                                                                          \
    } while (0)

/* Memory runs out at the readers' `starve`-th request (0: it does not), for that one or from there on: what they
 * then give is less, and never anything else wrong. */
static long starve, asked;
static int starveOn;
#define HOLD(c) ALWAYS((c) || starve) /* a promise of a reader that has the memory it needs */

static int runsOut(void) {
    return starve && (++asked == starve || (starveOn && asked > starve));
}

void* stateFuzzMalloc(size_t n) {
    return runsOut() ? NULL : malloc(n);
}

void* stateFuzzCalloc(size_t n, size_t size) {
    return runsOut() ? NULL : calloc(n, size);
}

void* stateFuzzRealloc(void* p, size_t n) {
    return runsOut() ? NULL : realloc(p, n);
}

/* ---- numbers ---------------------------------------------------------------------------------------- */

static uint64_t rngState;

static uint64_t rnd64(void) { /* splitmix64 */
    uint64_t z = (rngState += UINT64_C(0x9E3779B97F4A7C15));
    z = (z ^ (z >> 30)) * UINT64_C(0xBF58476D1CE4E5B9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94D049BB133111EB);
    return z ^ (z >> 31);
}

static size_t below(size_t n) {
    return n ? (size_t)(rnd64() % n) : 0;
}

/* ---- the file a target reads ------------------------------------------------------------------------- */

#define THE_FILE "statefuzz:input"
static uint8_t* memFile;
static size_t memSize;

FILE* stateFuzzOpen(const char* path, const char* mode) {
    if (strcmp(path, THE_FILE) != 0) {
        return strncmp(path, THE_FILE, sizeof THE_FILE - 1) == 0 ? NULL : fopen(path, mode); /* (its .mac: none) */
    }
    return fmemopen(memFile, memSize, "rb");
}

/* ---- F: a state file ----------------------------------------------------------------------------------- */

static int sameHeader(const StateHeader* a, const StateHeader* b) {
    return memcmp(a->buildId, b->buildId, 16) == 0 && strcmp(a->region, b->region) == 0 && a->disc == b->disc &&
           strcmp(a->serial, b->serial) == 0 && a->savedAt == b->savedAt && a->playTime == b->playTime &&
           a->mode == b->mode && a->place == b->place && strcmp(a->label, b->label) == 0 && a->flags == b->flags &&
           a->thumbW == b->thumbW && a->thumbH == b->thumbH && a->bodySize == b->bodySize &&
           a->bodyHash == b->bodyHash && a->engine == b->engine && strcmp(a->appVersion, b->appVersion) == 0 &&
           a->imageBias == b->imageBias && a->discId == b->discId && strcmp(a->discName, b->discName) == 0;
}

/* Printable ASCII alone (region, serial, appVersion). */
static void asciiHolds(const char* text, size_t size) {
    HOLD(memchr(text, 0, size));
    for (; *text; text++) HOLD((unsigned char)*text >= 0x20 && (unsigned char)*text < 0x7F);
}

/* Each UTF-8 text of a header ends inside it, is valid UTF-8, and holds no ASCII/C1/BiDi controls. */
static void textHolds(const char* text, size_t size) {
    const uint8_t* p = (const uint8_t*)text;
    const uint8_t* nul = memchr(p, 0, size);
    HOLD(nul != NULL);
    if (!nul) return;
    size_t len = (size_t)(nul - p);
    for (size_t i = 0; i < len;) {
        uint8_t c0 = p[i];
        if (c0 < 0x80) {
            HOLD(c0 >= 0x20 && c0 != 0x7F);
            i++;
        } else if (c0 >= 0xC2 && c0 <= 0xDF && i + 1 < len && (p[i + 1] & 0xC0u) == 0x80u) {
            uint32_t cp = ((uint32_t)(c0 & 0x1Fu) << 6) | (uint32_t)(p[i + 1] & 0x3Fu);
            HOLD(!(cp >= 0x80 && cp <= 0x9F) && cp != 0x061C);
            i += 2;
        } else if (c0 >= 0xE0 && c0 <= 0xEF && i + 2 < len && (p[i + 1] & 0xC0u) == 0x80u &&
                   (p[i + 2] & 0xC0u) == 0x80u && (c0 != 0xE0 || p[i + 1] >= 0xA0) &&
                   (c0 != 0xED || p[i + 1] <= 0x9F)) {
            uint32_t cp = ((uint32_t)(c0 & 0x0Fu) << 12) | ((uint32_t)(p[i + 1] & 0x3Fu) << 6) |
                          (uint32_t)(p[i + 2] & 0x3Fu);
            HOLD(cp != 0x200E && cp != 0x200F && !(cp >= 0x202A && cp <= 0x202E) &&
                 !(cp >= 0x2066 && cp <= 0x2069));
            i += 3;
        } else if (c0 >= 0xF0 && c0 <= 0xF4 && i + 3 < len && (p[i + 1] & 0xC0u) == 0x80u &&
                   (p[i + 2] & 0xC0u) == 0x80u && (p[i + 3] & 0xC0u) == 0x80u &&
                   (c0 != 0xF0 || p[i + 1] >= 0x90) && (c0 != 0xF4 || p[i + 1] <= 0x8F)) {
            i += 4;
        } else {
            HOLD(0);
            i++;
        }
    }
}

static void headerHolds(const StateHeader* h) {
    asciiHolds(h->region, sizeof h->region);
    asciiHolds(h->serial, sizeof h->serial);
    textHolds(h->label, sizeof h->label);
    asciiHolds(h->appVersion, sizeof h->appVersion);
    textHolds(h->discName, sizeof h->discName);
    HOLD(h->thumbW <= 1024 && h->thumbH <= 1024 && h->bodySize <= (128ull << 20));
}

/* A body two readers gave: the same bytes or neither, its chunks inside it. */
static void bodyHolds(int ok, const StateHeader* h, uint8_t* body, int also, const StateHeader* hh, uint8_t* bb) {
    HOLD(ok == also);
    if (ok) {
        HOLD(body && bb && sameHeader(h, hh) && memcmp(body, bb, (size_t)h->bodySize) == 0);
        HOLD(stateHash(body, (size_t)h->bodySize, 0) == h->bodyHash);
        StateChunkIter it;
        StateChunk c;
        uint64_t sum = 0;
        for (stateChunkBegin(&it, body, (size_t)h->bodySize); stateChunkNext(&it, &c);) {
            HOLD(c.data >= body && c.data + c.size <= body + h->bodySize);
            if (c.size) sum += c.data[c.size - 1];
        }
        HOLD(it.damaged || it.pos == h->bodySize || sum == UINT64_MAX);
    } else {
        HOLD(!body && !bb);
    }
    free(body);
    free(bb);
}

static int runFile(const uint8_t* d, size_t n) {
    StateHeader h, hh;
    uint8_t *thumb = NULL, *body, *bb;
    char why[200] = "", whyToo[200] = "";
    StateFileImage f;
    memFile = (uint8_t*)(uintptr_t)d;
    memSize = n;
    int also, ok = stateFileReadHeader(THE_FILE, &h, &thumb);
    int whole = stateFileImageRead(THE_FILE, &f, why, sizeof why);
    HOLD(ok == whole);
    if (!ok || !whole) {
        HOLD(!thumb && why[0]);
        also = stateFileRead(THE_FILE, &h, &body, why, sizeof why);
        HOLD(!also && !body);
        free(body);
        if (ok) free(thumb);
        if (whole) stateFileImageFree(&f);
        return 0;
    }
    headerHolds(&h);
    HOLD(sameHeader(&h, &f.header));
    if (thumb) {
        uint32_t sum = 0;
        HOLD(h.thumbW > 0 && h.thumbH > 0 && h.thumbW <= 320 && h.thumbH <= 240);
        for (size_t i = 0; i < (size_t)h.thumbW * h.thumbH * 3; i++) sum += thumb[i];
        HOLD(sum <= 255u * 320 * 240 * 3);
        free(thumb);
    }
    int exact = stateFileReadExactHeader(THE_FILE, &hh);
    HOLD(exact == f.hasExact && (!exact || sameHeader(&hh, &f.exact)));
    if (exact) headerHolds(&hh);

    int bodies = 0;
    ok = stateFileRead(THE_FILE, &h, &body, why, sizeof why);
    also = stateFileImageBody(&f, 0, &hh, &bb, whyToo, sizeof whyToo);
    bodyHolds(ok, &h, body, also, &hh, bb);
    bodies |= ok;
    ok = stateFileReadStored(THE_FILE, &h, &body, why, sizeof why);
    also = stateFileImageStored(&f, &hh, &bb, whyToo, sizeof whyToo);
    bodyHolds(ok, &h, body, also, &hh, bb);
    bodies |= ok;
    ok = stateFileReadExact(THE_FILE, &h, &body, why, sizeof why);
    also = stateFileImageBody(&f, 1, &hh, &bb, whyToo, sizeof whyToo);
    bodyHolds(ok, &h, body, also, &hh, bb);

    uint64_t ph1 = 0, ph2 = 0;
    int32_t sp1 = 0, sp2 = 0;
    int phOk = stateFileReadPortableHeader(THE_FILE, &ph1, &sp1, why, sizeof why);
    int phAlso = stateFileImagePortableHeader(&f, &ph2, &sp2, whyToo, sizeof whyToo);
    HOLD(phOk == phAlso && (!phOk || (ph1 == ph2 && sp1 == sp2)));

    StatePortable p, q;
    ok = stateFileReadPortable(THE_FILE, &p, why, sizeof why);
    also = stateFileImagePortable(&f, &q, whyToo, sizeof whyToo);
    HOLD(ok == also);
    if (ok && also) {
        HOLD(phOk && ph1 == p.schemaHash && sp1 == p.safePoint);
        HOLD(p.schemaHash == q.schemaHash && p.safePoint == q.safePoint && p.stringCount == q.stringCount);
        for (uint32_t i = 0; i < p.stringCount; i++) {
            const uint8_t* text;
            size_t len;
            HOLD(p.strings[i].len <= STATE_STRING_MAX && (size_t)p.strings[i].off + p.strings[i].len < p.poolSize);
            HOLD(p.pool[p.strings[i].off + p.strings[i].len] == 0 && (!i || p.strings[i - 1].addr < p.strings[i].addr));
            HOLD(statePortableStringAt(&p, p.strings[i].addr, &text, &len) && len == p.strings[i].len);
        }
        bodies = 1;
    }
    statePortableFree(&p);
    statePortableFree(&q);
    HOLD(stateFileTrusted(THE_FILE) == f.trusted);
    if (!f.signMalformed && f.signStatus != STATE_SIGN_INVALID) {
        uint8_t* imgThumb = NULL;
        (void)stateFileImageThumb(&f, &imgThumb);
        free(imgThumb);
    }
    if (f.signStatus == STATE_SIGN_VALID && f.signSchemaLen > 0) {
        uint8_t* emb = NULL;
        size_t embN = 0;
        if (stateFileImageEmbeddedSchema(&f, &emb, &embN, NULL, NULL, why, sizeof why)) {
            HOLD(emb != NULL && embN > 0);
            free(emb);
        }
    }
    StateFileImage memImg;
    int memOk = stateFileImageReadMemory(d, n, &memImg, whyToo, sizeof whyToo);
    HOLD(memOk == 1 && sameHeader(&f.header, &memImg.header) && f.signStatus == memImg.signStatus &&
         f.signMalformed == memImg.signMalformed && f.signSchemaLen == memImg.signSchemaLen);
    if (memOk) stateFileImageFree(&memImg);
    stateFileImageFree(&f);
    return bodies;
}

/* ---- S and P: a schema ------------------------------------------------------------------------------------ */

/* The variable holding addr by the reference's rule alone (statecanon var_at), one by one. */
static int32_t holdingByRule(const StateSchema* s, uint64_t addr) {
    int32_t n = stateSchemaVarCount(s), i = 0;
    while (i < n && stateSchemaVarAt(s, i)->addr <= addr) i++;
    for (i--; i >= 0;) {
        const StVar* v = stateSchemaVarAt(s, i);
        if (addr - v->addr < (uint64_t)(v->size > 0 ? v->size : 1)) return i;
        if (i < n - 1 && addr - v->addr > (UINT64_C(1) << 24)) break;
        i--;
        if (i >= 0 && addr - stateSchemaVarAt(s, i)->addr > (UINT64_C(1) << 22)) break;
    }
    return ST_NONE;
}

static void askAddress(const StateSchema* s, uint64_t v) {
    char id[600];
    uint64_t at = 0;
    int32_t i = stateSchemaVarHolding(s, v);
    HOLD(i >= ST_NONE && i < stateSchemaVarCount(s));
    HOLD(i == ST_NONE || stateSchemaVarAt(s, i)->addr <= v);
    HOLD(i == holdingByRule(s, v));
    if (stateSchemaFnIdentity(s, v, id, sizeof id)) {
        HOLD(strlen(id) < sizeof id);
        stateSchemaFnAddress(s, id);
        stateSchemaFnFind(s, id, &at);
    }
    stateSchemaFuncAtAddress(s, v);
    stateSchemaStateFunction(s, v);
    const StRange* r = stateSchemaNamedConstant(s, v);
    HOLD(!r || (r->lo <= v && v <= r->hi));
    stateSchemaReadOnly(s, v, &at);
    stateSchemaConstant(s, v);
    const char* name = stateSchemaSymbolBelow(s, v, &at);
    HOLD(!name || at <= v);
    stateSchemaSigFitsAt(s, v, "v(p)");
}

static void askSchema(const StateSchema* s) {
    enum { MOST = 200 }; /* of each kind */
    const char* why = NULL;
    uint64_t lo, hi, at;
    HOLD(stateSchemaVersion(s) && stateSchemaExe(s) && stateSchemaImageId(s));
    stateSchemaPortable(s, &why);
    int32_t types = stateSchemaTypeCount(s), n;
    HOLD(types >= 0 && types <= 1 << 22);
    for (int32_t i = 0; i < types && i < MOST; i++) {
        const StType* t = stateSchemaTypeAt(s, i);
        HOLD(t->to >= ST_NONE && t->to < types && t->of >= ST_NONE && t->of < types && t->size >= 0);
        for (int32_t f = 0; f < t->fieldCount; f++) {
            HOLD(t->fields[f].type >= ST_NONE && t->fields[f].type < types && t->fields[f].name);
        }
        n = stateSchemaType(s, t->tid);
        HOLD(n >= 0 && n < types && strcmp(stateSchemaTypeAt(s, n)->tid, t->tid) == 0);
        n = stateSchemaTypeNamed(s, t->name);
        HOLD(n >= ST_NONE && n < types);
        stateSchemaTidName(s, i);
        const StCounted* c = stateSchemaCounted(s, i);
        const StUnion* u = stateSchemaUnion(s, i);
        HOLD((!c || (c->name && c->array)) && (!u || u->name));
        for (int32_t k = 0; u && k < u->viewCount; k++) HOLD(u->views[k]);
        if (t->sig) stateSchemaSigFits(t->sig, t->sig);
    }
    n = stateSchemaVarCount(s);
    for (int32_t i = 0; i < n && i < MOST; i++) {
        const StVar* v = stateSchemaVarAt(s, i);
        HOLD(v->id && v->name && v->type >= ST_NONE && v->type < types && (!i || stateSchemaVarAt(s, i - 1)->addr < v->addr));
        int32_t k = stateSchemaVarById(s, v->id);
        HOLD(k >= 0 && k < n && strcmp(stateSchemaVarAt(s, k)->id, v->id) == 0);
        k = stateSchemaVarNamed(s, v->name);
        HOLD(k >= 0 && k < n);
        if (v->platform) stateSchemaPlatformVar(s, v->platform, v->name);
        askAddress(s, v->addr);
        askAddress(s, v->addr + (uint64_t)v->size);
        askAddress(s, v->addr + (uint64_t)v->size - 1);
    }
    n = stateSchemaFuncCount(s);
    for (int32_t i = 0; i < n && i < MOST; i++) {
        const StFunc* fn = stateSchemaFuncAt(s, i);
        askAddress(s, fn->addr);
        stateSchemaFnAddress(s, fn->id);
        if (fn->sig) {
            stateSchemaSigFits(fn->sig, "v()");
            stateSchemaSigFits("i(ip?)", fn->sig);
        }
        stateSchemaSymbolSig(s, fn->name);
    }
    n = stateSchemaSymbolCount(s);
    for (int32_t i = 0; i < n && i < MOST; i++) {
        const StSymbol* y = stateSchemaSymbolAt(s, i);
        askAddress(s, y->addr);
        stateSchemaSymbolAddress(s, y->name);
        HOLD(stateSchemaSymbolFind(s, y->name, &at) && stateSchemaSymbolNamed(s, y->name));
    }
    n = stateSchemaReadOnlyCount(s);
    for (int32_t i = 0; i < n && i < MOST; i++) {
        stateSchemaReadOnlyAt(s, i, &lo, &hi, &at);
        askAddress(s, lo);
        askAddress(s, hi);
    }
    n = stateSchemaConstantCount(s);
    for (int32_t i = 0; i < n && i < MOST; i++) {
        stateSchemaConstantAt(s, i, &lo, &hi);
        askAddress(s, lo);
        askAddress(s, hi - 1);
    }
    n = stateSchemaScratchCount(s);
    for (int32_t i = 0; i < n && i < MOST; i++) askAddress(s, stateSchemaScratch(s, i).lo);
    n = stateSchemaSectionCount(s);
    for (int32_t i = 0; i < n && i < MOST; i++) {
        StRange r = stateSchemaSectionAt(s, i);
        HOLD(r.name && stateSchemaSection(s, r.name).name);
        askAddress(s, r.lo);
        askAddress(s, r.hi);
    }
    static const char* const regions[] = {"heapArena", "gameStack", "pcScratchpad"};
    for (int i = 0; i < 3; i++) {
        StRange r = stateSchemaRegion(s, regions[i]);
        askAddress(s, r.lo);
        askAddress(s, r.hi);
    }
    static const uint64_t ends[] = {0, 1, UINT32_MAX, INT64_MAX, UINT64_MAX};
    for (int i = 0; i < 5; i++) askAddress(s, ends[i]);
    for (int k = 0; k < 8 && stateSchemaPartFileAt(s, "hw", k); k++) {
    }
    stateSchemaPartFile(s, "battlespeed");
    for (uint32_t h = 0x10; h < 0x18; h++) stateSchemaHeapType(s, h);
    stateSchemaHeapType(s, PAIR_HASH);
    stateSchemaCountedNamed(s, "Listed");
    stateSchemaUnionNamed(s, "Tagged");
    n = stateSchemaRuleCount(s);
    for (int32_t i = 0; i < n && i < MOST; i++) {
        const StRule* r = stateSchemaRuleAt(s, i);
        for (int32_t k = 0; k < r->tidCount; k++) HOLD(r->tids[k] && r->types[k] >= ST_NONE && r->types[k] < types);
        for (int32_t k = 0; k < r->nameCount; k++) HOLD(r->names[k]);
        HOLD(!r->readable || r->mapCount >= 0);
    }
    stateSchemaRevision(s);
    stateSchemaRulesLanguage(s);
}

static int runSchema(const uint8_t* d, size_t n) {
    char err[300] = "";
    StateSchema* s = stateSchemaParseAt((const char*)d, n, n & 1 ? UINT64_C(0x7F1234560000) : 0, err, sizeof err);
    if (!s) {
        HOLD(err[0]);
        return 0;
    }
    askSchema(s);
    stateSchemaFree(s);
    return 1;
}

static int runPacked(const uint8_t* d, size_t n) {
    char err[300] = "", why[300] = "";
    uint8_t* json;
    size_t size;
    int trusted;
    memFile = (uint8_t*)(uintptr_t)d;
    memSize = n;
    StateSchema* s = stateSchemaLoadAt(THE_FILE, 0, err, sizeof err);
    int ok = stateSchemaFileReadTrusted(THE_FILE, &json, &size, &trusted, why, sizeof why);
    HOLD(!trusted && (s || err[0]) && (ok ? json && json[size] == 0 : !json && why[0]));
    HOLD(!s || ok || n < 16 || memcmp(d, "XGSCHEMA", 8) != 0); /* (a plain text loads by its path alone) */
    if (s) askSchema(s);
    stateSchemaFree(s);
    free(json);
    return ok;
}

/* ---- C and G: a conversion, its result ---------------------------------------------------------------------- */

/* The two builds of a conversion: what the reader has of its own, and the writer's as seeds. */
typedef struct {
    char* writerText;
    uint64_t writerBias; /* where the writer's image sat */
    Bytes writerBody;
    StateSchema* reader;
    Bytes readerBody;
    int program; /* the reader is stateprogram.h's program: programHolds */
} Pair;

static Pair pairs[5];
#define PAIRS ((int)(sizeof pairs / sizeof pairs[0]))
#define PROGRAM_PAIR 3

/* The strings of the writer's table, whatever address is asked for: among them the reader's own. */
static int hostileString(void* user, uint64_t addr, const uint8_t** text, size_t* len) {
    static uint8_t longest[4097];
    static const struct {
        const char* text;
        size_t n;
    } some[] = {{"hello", 5}, {"", 0}, {"\xFF\xFE", 2}, {"a\0b", 3}, {"%s%n", 4}};
    (void)user;
    if (addr & 8) return 0;
    size_t i = (size_t)(addr & 7);
    if (i >= sizeof some / sizeof some[0]) {
        memset(longest, 'x', sizeof longest - 1);
        *text = longest;
        *len = sizeof longest - 1;
    } else {
        *text = (const uint8_t*)some[i].text;
        *len = some[i].n;
    }
    return 1;
}

static uint8_t readerText[0x100 + 4096];
static StateRoStrings* readerStrings[2]; /* the program's, stateconverttest's B's */

static int within(uint64_t v, uint64_t lo, uint64_t size) {
    return v >= lo && v - lo <= size; /* (just past an object's end is still its own: C's rule) */
}

/* What the chunks of a body are, found by this file's own walk. */
typedef struct {
    const uint8_t *data, *sound, *heap, *queue, *holder;
    size_t queueSize;
    int thing;
} Seen;

static int seeProgram(const uint8_t* b, size_t n, Seen* z) {
    memset(z, 0, sizeof *z);
    for (size_t at = 0; at < n;) {
        size_t tl = b[at], head = 1 + tl + 4;
        if (n - at < head) return 0;
        size_t size = (size_t)get32(b + at + 1 + tl);
        if (size > n - at - head) return 0;
        const uint8_t* tag = b + at + 1;
        const uint8_t* data = b + at + head;
#define TAGGED(t) (tl == sizeof t - 1 && memcmp(tag, t, tl) == 0)
        if (TAGGED("mem.main.data") && size == DATA_SIZE && !z->data) z->data = data;
        else if (TAGGED("mem.main.bss") && size == SOUND_SIZE && !z->sound) z->sound = data;
        else if (TAGGED("mem.heap") && size == HEAP_SIZE && !z->heap) z->heap = data;
        else if (TAGGED("hw.thing") && size == 4 && !z->thing) z->thing = 1;
        else if (TAGGED("hw.queue") && !z->queue) z->queue = data, z->queueSize = size;
        else if (TAGGED("hw.holder") && size == 16 && !z->holder) z->holder = data;
        else return 0; /* another shape than a state's: the loader refuses it */
#undef TAGGED
        at += head + size;
    }
    return z->data && z->heap;
}

static int anObject(const Seen* z, uint64_t v) {
    return v == 0 || within(v, DATA, DATA_SIZE) || within(v, SOUND, SOUND_SIZE) || within(v, HEAP, HEAP_SIZE) ||
           v == STACK || within(v, PAD, PAD_SIZE) || (z->thing && v >= THING && v < THING + 4) ||
           (z->holder && v >= HOLDER && v < HOLDER + 16) ||
           (z->queue && z->queueSize == 8 && v >= HOLDER - 16 && v < HOLDER - 8);
}

static int aPointer(const Seen* z, uint64_t v) {
    return anObject(z, v) || within(v, CONSTANT, CONSTANT_SIZE);
}

static int aLink(const Seen* z, uint64_t v) {
    v &= UINT64_C(0x00FFFFFFFFFFFFFF);
    return v == UINT64_C(0x00FFFFFFFFFFFFFF) || anObject(z, v);
}

/* No word of the state that the program takes for an address names what is not the program's. NULL, or which does. */
static const char* programWrong(const uint8_t* b, size_t n) {
    Seen z;
    if (!seeProgram(b, n, &z)) return NULL;
    const uint8_t* d = z.data;
    uint64_t v = get64(d + NUMBER);
    if (!aPointer(&z, get64(d + PTR))) return "a data pointer";
    if (!aPointer(&z, get64(d + TEXT)) && get64(d + TEXT) != GAMEFN) return "a string"; /* (bytes may be code's) */
    if (get64(d + FN) != 0 && get64(d + FN) != GAMEFN) return "a function pointer";
    if (!aPointer(&z, get64(d + ANY)) && get64(d + ANY) != GAMEFN) return "an untyped pointer";
    if (!aPointer(&z, v) && v != GAMEFN && v > UINT32_MAX && v < (uint64_t)INT32_MIN) return "an address in a number";
    if (!aLink(&z, get64(d + LINK)) || !aLink(&z, get64(d + LAST))) return "a link";
    if (!aPointer(&z, get64(d + BOTH)) && get64(d + BOTH) != GAMEFN) return "a union's word";
    if (!aPointer(&z, get64(d + MIXED)) && !aLink(&z, get64(d + MIXED))) return "a union's pointer or link";
    int32_t which = (int32_t)get32(d + CHOSEN);
    v = get64(d + CHOSEN + 8);
    if (which == 1 ? v != 0 && v != GAMEFN : which != 0 && !aPointer(&z, v) && (which == 2 || v != GAMEFN)) {
        return "a chosen union's word"; /* (0 says it is a number: any) */
    }
    for (size_t at = RANGES + 8; at < RANGES + 72; at += 16) {
        v = get64(d + at);
        if (!aPointer(&z, v) && v != GAMEFN && v > UINT32_MAX && v < (uint64_t)INT32_MIN) return "a recorded range's address";
    }
    for (size_t at = 8; at + 8 <= z.queueSize && z.queueSize % 16 == 0; at += 16) {
        if (!aPointer(&z, get64(z.queue + at))) return "a part's array";
    }
    if (z.holder && !aPointer(&z, get64(z.holder + 8))) return "a part's struct";

    /* the memory's blocks, as the game walks them */
    uint64_t first = get64(d + FIRST);
    if (first < HEAP + 16 || first > HEAP + HEAP_SIZE) return "the first block";
    size_t at = (size_t)(first - HEAP - 16);
    for (int i = 0;; i++) {
        if (i == HEAP_SIZE / 16 || at + 16 > HEAP_SIZE) return "a chain without an end";
        const uint8_t* h = z.heap + at;
        uint64_t next = get64(h);
        uint32_t type = get32(h + 12);
        if ((get32(h + 8) >> 21 & 15) == 1) return aPointer(&z, next) || next == GAMEFN || next < 0x10000 ? NULL : "the end's next";
        if (next < HEAP + at + 32 || next > HEAP + HEAP_SIZE) return "a next block";
        const uint8_t* p = h + 16;
        size_t size = (size_t)(next - 16 - HEAP - at - 16);
        int free = (get32(h + 8) >> 21 & 15) == 0, marked = 0;
        for (size_t r = RANGES + 8; r < RANGES + 72; r += 16) marked += within(get64(d + r), HEAP + at + 16, size);
        /* A free block's words are nobody's. One with ranges recorded in it is of its type up to the first alone (a
         * sender may as well say it is bytes: nothing in a state tells what a block really is). */
        if (free || marked) type = RANGED;
        for (size_t o = 0; type == PAIR && o + 16 <= size; o += 16) {
            if (!aPointer(&z, get64(p + o + 8))) return "a block's struct";
        }
        for (size_t o = 0; type == PLAIN && o + 8 <= size; o += 8) {
            if (!aPointer(&z, get64(p + o))) return "a block's pointers";
        }
        for (size_t o = 0; type == WORDS && o + 8 <= size; o += 8) {
            v = get64(p + o);
            if (!aPointer(&z, v) && v != GAMEFN && v >= 0x10000) return "a block of pointers";
        }
        for (size_t o = 0; type == TAGS && o + 8 <= size; o += 8) {
            if (!aLink(&z, get64(p + o))) return "an ordering table";
        }
        size_t longs = size < 48 ? size : size / 48 * 48; /* whole ones, or the first fields of one */
        for (size_t o = 8; type == LONG && o + 8 <= longs; o += 16) {
            if (!aPointer(&z, get64(p + o))) return "a long block's struct";
        }
        uint64_t from = get64(d + RANGES + 8) - (uint64_t)(p - z.heap) - HEAP; /* the only recorded range, from this block's start */
        int32_t times = (int32_t)get32(d + RANGES + 20);
        int ranged = !free && get32(h + 12) == RANGED && marked == 1 && get32(d + RANGES) == 1 && get32(d + RANGES + 16) == PAIR && from < size;
        for (size_t o = (size_t)from + 8; ranged && times > 0 && o + 8 <= size; o += 16, times--) {
            if (!aPointer(&z, get64(p + o))) return "a recorded range's struct";
        }
        if (type == LISTED && size >= 8) {
            int32_t count = (int32_t)get32(p);
            for (int32_t k = 0; count > 0 && (size_t)count <= (size - 8) / 8 && k < count; k++) {
                if (!aPointer(&z, get64(p + 8 + 8 * (size_t)k))) return "a counted array";
            }
        }
        at = (size_t)(next - HEAP - 16);
    }
}

/* What programWrong says of a result, and the result itself where a person reads it (replay). */
static void programHolds(const uint8_t* body, size_t n) {
    const char* wrong = programWrong(body, n);
    if (!wrong) return;
    fprintf(stderr, "statefuzz: %s names what is not the program's\n", wrong);
    StateChunkIter it;
    StateChunk c;
    for (stateChunkBegin(&it, body, n); saysWhy && stateChunkNext(&it, &c);) {
        printf("  %.*s, %u bytes\n", c.tagLen, (const char*)c.tag, (unsigned)c.size);
        for (size_t at = 0; at + 8 <= c.size; at += 8) {
            if (get64(c.data + at)) printf("    +%03zx %016llx\n", at, (unsigned long long)get64(c.data + at));
        }
    }
    ALWAYS(!wrong);
}

/* The guard once more over a result: nothing left. */
static void nothingLeft(const uint8_t* body, size_t n, const StateSchema* reader) {
    char err[300] = "";
    uint8_t* again = malloc(n ? n : 1);
    ALWAYS(again);
    if (n) memcpy(again, body, n);
    StateConvertResult r;
    long hungry = starve;
    starve = 0;
    ALWAYS(stateConvertGuard(again, n, reader, 1, &r, err, sizeof err));
    starve = hungry;
    for (int32_t i = 0; i < r.decodeWarningCount; i++) fprintf(stderr, "  %s: %lld\n", r.decodeWarnings[i].text, (long long)r.decodeWarnings[i].count);
    for (size_t i = 0, said = 0; i < n && said < 8; i++) {
        if (again[i] != body[i]) fprintf(stderr, "  byte %zu: %02x, then %02x\n", i, body[i], again[i]), said++;
    }
    ALWAYS(r.decodeWarningCount == 0 && memcmp(again, body, n) == 0);
    stateConvertResultFree(&r);
    free(again);
}

static int runConvert(const uint8_t* d, size_t n) {
    char err[300] = "";
    if (n < 5 || d[0] < '0' || d[0] >= '0' + PAIRS) return 0;
    const Pair* p = &pairs[d[0] - '0'];
    size_t tn = get32(d + 1);
    if (tn > n - 5) return 0;
    StateSchema* writer = stateSchemaParseAt((const char*)d + 5, tn, p->writerBias, err, sizeof err);
    if (!writer) return 0;
    const uint8_t* body = d + 5 + tn;
    size_t size = n - 5 - tn;
    /* as a load does it: a template of the reader's own state with the writer's sizes, then the conversion */
    uint8_t* template = NULL;
    size_t templateSize = 0;
    int ok = stateConvertTemplate(p->readerBody.p, p->readerBody.n, p->reader, body, size, &template, &templateSize, err,
                                  sizeof err);
    HOLD(ok ? template != NULL : err[0] != 0);
    if (ok) {
        StateStrings hostile = {NULL, hostileString, NULL};
        StateConvertSide ws = {body, size, writer, hostile};
        StateConvertSide rs = {template, templateSize, p->reader, stateRoStrings(readerStrings[!p->program])};
        StateConvertResult r;
        err[0] = 0;
        ok = stateConvert(&ws, &rs, 1, &r, err, sizeof err);
        HOLD(ok || err[0]);
        if (ok) {
            StateChunkIter it, own;
            StateChunk c, o;
            stateChunkBegin(&it, r.body, r.size);
            stateChunkBegin(&own, template, templateSize);
            while (stateChunkNext(&own, &o)) { /* the reader's chunks in the reader's order */
                HOLD(stateChunkNext(&it, &c) && c.tagLen == o.tagLen && memcmp(c.tag, o.tag, (size_t)c.tagLen) == 0);
            }
            HOLD(!stateChunkNext(&it, &c) && !it.damaged && r.safePoint);
            nothingLeft(r.body, r.size, p->reader);
            if (theControl == 7 && p->program) { /* a converter whose result nothing guards: the writer's address stays */
                put64(r.body + 18 + PTR, UINT64_C(0x7F0000001000));
            }
            if (p->program) programHolds(r.body, r.size);
        }
        stateConvertResultFree(&r);
        StateConvertResult asked;
        char whyNot[300];
        if (stateConvertEncode(&ws, &asked, whyNot, sizeof whyNot)) stateConvertResultFree(&asked);
    }
    if (saysWhy && !ok) printf("  %s\n", err);
    free(template);
    stateSchemaFree(writer);
    return ok;
}

static int runGuard(const uint8_t* d, size_t n) {
    char err[300] = "";
    uint8_t* body = malloc(n ? n : 1);
    ALWAYS(body);
    if (n) memcpy(body, d, n);
    StateConvertResult r;
    int ok = stateConvertGuard(body, n, pairs[PROGRAM_PAIR].reader, 1, &r, err, sizeof err);
    HOLD(ok || err[0]);
    if (ok) {
        nothingLeft(body, n, pairs[PROGRAM_PAIR].reader);
        programHolds(theControl == 8 ? d : body, n); /* (8: no guard at all) */
    }
    stateConvertResultFree(&r);
    free(body);
    return ok;
}

enum { HUNGER = 3 }; /* after a small letter: u16 the request that gets no memory, whether all after it do neither */

/* An input through its target, in a block of exactly its size: 1 when it was accepted. */
static int run(const uint8_t* d, size_t n) {
    int hungry = n > HUNGER && d[0] >= 'a';
    const char* t = n ? memchr(targets, hungry ? d[0] - 32 : d[0], sizeof targets - 1) : NULL;
    if (!t) return 0;
    size_t head = 1 + (hungry ? HUNGER : 0), size = n - head;
    uint8_t* own = malloc(size ? size : 1);
    ALWAYS(own);
    memcpy(own, d + head, size);
    curIn = d;
    curN = n;
    asked = 0;
    starve = hungry ? 1 + d[1] + 256 * (long)d[2] : 0;
    starveOn = hungry && (d[3] & 1);
    int ok = *t == 'F' ? runFile(own, size) : *t == 'P' ? runPacked(own, size) : *t == 'S' ? runSchema(own, size)
             : *t == 'C' ? runConvert(own, size) : runGuard(own, size);
    curIn = NULL;
    starve = 0;
    inputs[t - targets]++;
    accepted[t - targets] += (unsigned)ok;
    free(own);
    return ok;
}

/* ---- changes ------------------------------------------------------------------------------------------------- */

static void cut(Bytes* b, size_t at, size_t n) {
    if (at >= b->n) return;
    if (n > b->n - at) n = b->n - at;
    memmove(b->p + at, b->p + at + n, b->n - at - n);
    b->n -= n;
}

static void insert(Bytes* b, size_t at, const void* d, size_t n) {
    uint8_t* copy = malloc(n ? n : 1); /* (d may be b's own) */
    ALWAYS(copy);
    if (n) memcpy(copy, d, n);
    if (at > b->n) at = b->n;
    size_t was = b->n;
    bytesAdd(b, copy, n);
    memmove(b->p + at + n, b->p + at, was - at);
    if (n) memcpy(b->p + at, copy, n);
    free(copy);
}

static uint64_t aNumber(void) {
    static const uint64_t some[] = {0, 1, 2, 3, 4, 5, 7, 8, 15, 16, 17, 31, 32, 63, 64, 65, 255, 256, 4095, 4096, 4097, 65535, 65536,
                                    0x7FFFFF, 0xFFFFFF, 0x1000000, 0x3FFFFFFF, 0x40000000, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFE,
                                    0xFFFFFFFF, UINT64_C(0x100000000), UINT64_C(0x1FFFFFFFF), UINT64_C(0x3FFFFFFFFFFFFFFF),
                                    UINT64_C(0x7FFFFFFFFFFFFFF8), INT64_MAX, UINT64_C(0x8000000000000000),
                                    UINT64_C(0xFFFFFFFF80000000), UINT64_C(0xFFFFFFFFFFFFFFF0), UINT64_MAX};
    uint64_t v = some[below(sizeof some / sizeof some[0])];
    return below(4) ? v : v + below(33) - 16;
}

/* An address as the pairs' programs have them, the writer's or the reader's, or near one. */
static uint64_t anAddress(uint64_t bias) {
    static const uint64_t places[] = {DATA, DATA + PTR, DATA + 0x40, CONSTANT, CONSTANT + 0x40, PORTDATA, SOUND, SOUND + 32, SOUND + 80,
                                      THING, SECRET, SECRET + 16, HOLDER, HEAP, HEAP + BLOCK, HEAP + BLOCK2, HEAP + 0x30, HEAP + HEAP_SIZE,
                                      STACK, STACK + 0x800, PAD, PAD + PAD_SIZE, GAMEFN, PORTFN};
    uint64_t v = places[below(sizeof places / sizeof places[0])];
    if (below(2)) v += 8 * below(20);
    if (below(8) == 0) v += below(16) - 8;
    if (below(4)) v += bias;
    if (below(6) == 0) v |= (uint64_t)below(256) << 56;
    return v;
}

/* One change to a body: its words, its chunks. */
static void changeBody(Bytes* b, uint64_t bias) {
    struct {
        size_t at, data, size;
    } c[64];
    int n = 0;
    StateChunkIter it;
    StateChunk k;
    for (stateChunkBegin(&it, b->p, b->n); n < 64 && stateChunkNext(&it, &k); n++) {
        c[n].at = k.at;
        c[n].data = (size_t)(k.data - b->p);
        c[n].size = k.size;
    }
    int i = n ? (int)below((size_t)n) : 0;
    size_t whole = n ? c[i].data + c[i].size - c[i].at : 0;
    switch (n ? below(16) : 15) {
    case 0: case 1: case 2: case 3: case 4: case 5: case 6: /* a word */
        if (c[i].size >= 8) put64(b->p + c[i].data + 8 * below(c[i].size / 8), below(4) ? anAddress(bias) : aNumber());
        break;
    case 7: case 8: /* a number */
        if (c[i].size >= 4) put32(b->p + c[i].data + 4 * below(c[i].size / 4), (uint32_t)aNumber());
        break;
    case 9: /* a block's header: its type, its user, the next */
        if (c[i].size >= 32) {
            uint8_t* h = b->p + c[i].data + 16 * below(c[i].size / 16);
            static const uint32_t some[] = {PAIR, WORDS, TAGS, PRIMS, LISTED, SAMPLES, LONG, PLAIN, PAIR_HASH, PTRS_HASH, SAMPLES_HASH, RANGED};
            if (below(2)) put32(h + 12, some[below(sizeof some / sizeof some[0])]);
            else if (below(2)) put32(h + 8, (uint32_t)below(8) << 21);
            else put64(h, get64(h) + 16 * below(9) - 64);
        }
        break;
    case 10: /* a chunk's size, what follows as it is */
        put32(b->p + c[i].data - 4, (uint32_t)(below(2) ? aNumber() : c[i].size + below(65) - 32));
        break;
    case 11: { /* a chunk of another size */
        size_t more = 1 + below(64);
        uint8_t zero[64] = {0};
        if (below(2)) insert(b, c[i].data + below(c[i].size + 1), zero, more);
        else more = more < c[i].size ? more : c[i].size, cut(b, c[i].data + c[i].size - more, more), more = 0 - more;
        put32(b->p + c[i].data - 4, (uint32_t)(c[i].size + more));
        break;
    }
    case 12: /* a chunk twice, or gone */
        if (below(2)) insert(b, c[below((size_t)n)].at, b->p + c[i].at, whole);
        else cut(b, c[i].at, whole);
        break;
    case 13: { /* a chunk under another's name */
        int j = (int)below((size_t)n);
        Bytes tag = {0};
        bytesAdd(&tag, b->p + c[j].at, (size_t)b->p[c[j].at] + 1);
        cut(b, c[i].at, (size_t)b->p[c[i].at] + 1);
        insert(b, c[i].at, tag.p, tag.n);
        free(tag.p);
        break;
    }
    case 14:
        b->n = below(b->n + 1);
        break;
    default:
        for (size_t k2 = 1 + below(4); k2 && b->n; k2--) b->p[below(b->n)] = (uint8_t)rnd64();
    }
}

/* A value of a JSON text: where it starts and ends (a list or an object with all in it), by kind. */
typedef struct {
    size_t at, end;
    char kind; /* '0' a number, '"' a string, 'l' a literal, '[', '{' */
} Value;

static int valuesOf(const Bytes* t, Value* v, int most) {
    int n = 0, open[64], depth = 0;
    for (size_t i = 0; i < t->n && n < most;) {
        uint8_t ch = t->p[i];
        size_t from = i;
        if (ch == '"') {
            for (i++; i < t->n && t->p[i] != '"'; i++) i += t->p[i] == '\\';
            i = i < t->n ? i + 1 : t->n;
            v[n++] = (Value){from, i, '"'};
        } else if (ch == '-' || (ch >= '0' && ch <= '9')) {
            while (i < t->n && strchr("+-.eE0123456789", t->p[i]) && t->p[i]) i++;
            v[n++] = (Value){from, i, '0'};
        } else if (ch >= 'a' && ch <= 'z') {
            while (i < t->n && t->p[i] >= 'a' && t->p[i] <= 'z') i++;
            v[n++] = (Value){from, i, 'l'};
        } else {
            if ((ch == '[' || ch == '{') && depth < 64) {
                open[depth++] = n;
                v[n++] = (Value){from, t->n, (char)ch};
            } else if ((ch == ']' || ch == '}') && depth > 0) {
                v[open[--depth]].end = i + 1;
            }
            i++;
        }
    }
    return n;
}

static void replace(Bytes* t, const Value* v, const void* d, size_t n) {
    uint8_t* copy = malloc(n ? n : 1);
    ALWAYS(copy);
    if (n) memcpy(copy, d, n);
    cut(t, v->at, v->end - v->at);
    insert(t, v->at, copy, n);
    free(copy);
}

/* One change to a schema's text: a value of it for another. */
static void changeText(Bytes* t) {
    enum { MOST = 4096 };
    static Value v[MOST];
    char text[64];
    int n = valuesOf(t, v, MOST);
    if (n == 0 || t->n > (1u << 20)) {
        if (t->n) t->p[below(t->n)] = (uint8_t)rnd64();
        return;
    }
    const Value* a = &v[below((size_t)n)];
    const Value* b = &v[below((size_t)n)];
    size_t what = below(16);
    char kind = what < 6 ? '0' : what < 9 ? '"' : 0;
    for (int tries = 0; kind && tries < 64 && a->kind != kind; tries++) a = &v[below((size_t)n)];
    for (int tries = 0; kind && tries < 64 && b->kind != kind; tries++) b = &v[below((size_t)n)];
    switch (what) {
    case 0: case 1: { /* a number */
        uint64_t x = below(3) ? aNumber() : anAddress(0);
        snprintf(text, sizeof text, below(4) ? "%llu" : "%lld", (unsigned long long)x);
        replace(t, a, text, strlen(text));
        break;
    }
    case 2: case 3: /* near what it was */
        snprintf(text, sizeof text, "%.*s", (int)(a->end - a->at), (const char*)t->p + a->at);
        snprintf(text, sizeof text, "%lld", (long long)((uint64_t)strtoll(text, NULL, 10) + below(33) - 16));
        replace(t, a, text, strlen(text));
        break;
    case 4: case 5: case 6: case 7: case 9: case 10: /* another value of the text, of its kind or any */
        replace(t, a, t->p + b->at, b->end - b->at);
        break;
    case 8: { /* a long name */
        Bytes s = {0};
        bytesAdd(&s, "\"", 1);
        for (size_t k = below(9000); k; k--) bytesAdd(&s, "n", 1);
        bytesAdd(&s, "\"", 1);
        replace(t, a, s.p, s.n);
        free(s.p);
        break;
    }
    case 11: {
        static const char* const other[] = {"null", "true", "false", "0", "\"\"", "[]", "{}", "-1", "1e3", "[[0,0]]"};
        const char* o = other[below(10)];
        replace(t, a, o, strlen(o));
        break;
    }
    case 12: case 13: { /* gone, with its key and a comma */
        size_t at = a->at, end = a->end;
        if (at >= 2 && a > v && t->p[a[-1].end] == ':' && a[-1].kind == '"') at = a[-1].at;
        while (end < t->n && t->p[end] == ' ') end++;
        if (end < t->n && t->p[end] == ',') end++;
        cut(t, at, end - at);
        break;
    }
    case 14: { /* many times over */
        size_t len = a->end - a->at, times = 1 + below(len < 300 ? 200 : 3);
        Bytes many = {0};
        for (size_t k = 0; k < times; k++) {
            bytesAdd(&many, t->p + a->at, len);
            bytesAdd(&many, ",", 1);
        }
        insert(t, a->at, many.p, many.n);
        free(many.p);
        break;
    }
    default:
        t->p[below(t->n)] = (uint8_t)rnd64();
    }
}

/* A state file whose sums fit what is in it, when its header says where that is: a changed body and a changed trailer
 * would else end at their hashes. */
static void mendFile(Bytes* f) {
    if (f->n < HEADER_SIZE) return;
    uint64_t at = HEADER_SIZE + (uint64_t)get32(f->p + 216), bp = get64(f->p + 224), raw = get64(f->p + 200);
    if (at > f->n || bp > f->n - at || raw > (1u << 22)) return;
    uint8_t* body = malloc(raw ? (size_t)raw : 1);
    if (body && stateUnpack(f->p + at, (size_t)bp, body, (size_t)raw)) put64(f->p + 208, stateHash(body, (size_t)raw, 0));
    free(body);
    size_t trailer = (size_t)(at + bp);
    if (f->n - trailer >= 48) {
        if (below(2)) put64(f->p + trailer + 16, f->n - trailer - 24);
        put64(f->p + f->n - 8, stateHash(f->p + trailer, f->n - trailer - 8, 0));
    }
}

/* The bytes in the form a packed stream has them unpacked: blocks as they are. */
static void stored(Bytes* out, const uint8_t* p, size_t n) {
    for (size_t at = 0; at < n || (n == 0 && at == 0); at += STATE_PACK_BLOCK) {
        uint8_t head[8];
        size_t raw = n - at < STATE_PACK_BLOCK ? n - at : STATE_PACK_BLOCK;
        put32(head, (uint32_t)raw);
        put32(head + 4, (uint32_t)raw);
        bytesAdd(out, head, 8);
        bytesAdd(out, p + at, raw);
        if (n == 0) break;
    }
}

/* One change to a state file. */
static void changeFile(Bytes* f) {
    static const struct {
        int at, n;
    } fields[] = {{8, 4}, {12, 4}, {32, 4}, {36, 4}, {56, 4}, {64, 8}, {72, 4}, {76, 4}, {80, 4}, {180, 4}, {192, 4}, {196, 4},
                  {200, 8}, {216, 4}, {220, 4}, {224, 8}, {232, 8}};
    if (f->n < HEADER_SIZE) {
        if (f->n) f->p[below(f->n)] = (uint8_t)rnd64();
        return;
    }
    uint64_t at = HEADER_SIZE + (uint64_t)get32(f->p + 216), bp = get64(f->p + 224), raw = get64(f->p + 200);
    int placed = at <= f->n && bp <= f->n - at && raw <= (1u << 22);
    switch (below(10)) {
    case 0: case 1: case 2: { /* a field of the header */
        size_t i = below(sizeof fields / sizeof fields[0]);
        uint64_t v = below(3) ? aNumber() : (uint64_t)f->n + below(65) - 32;
        if (fields[i].at == 180 && below(3)) v = below(16);
        if (fields[i].n == 8) put64(f->p + fields[i].at, v);
        else put32(f->p + fields[i].at, (uint32_t)v);
        break;
    }
    case 3: { /* a text of the header */
        size_t from = below(2) ? 84 : below(2) ? 240 : 40, n = from == 84 ? 96 : 16;
        for (size_t k = 0; k < n; k++) f->p[from + k] = (uint8_t)(below(3) ? rnd64() : 0);
        break;
    }
    case 4: case 5: case 6: /* the body, changed as a body, its hash its own again */
        if (placed) {
            Bytes body = {0}, packed = {0};
            uint8_t* out = malloc(raw ? (size_t)raw : 1);
            if (out && stateUnpack(f->p + at, (size_t)bp, out, (size_t)raw)) {
                bytesAdd(&body, out, (size_t)raw);
                changeBody(&body, 0);
                if (below(2)) {
                    stored(&packed, body.p, body.n);
                } else {
                    packed.p = malloc(statePackBound(body.n));
                    packed.n = packed.p ? statePack(body.p ? body.p : (const uint8_t*)"", body.n, packed.p) : 0;
                }
                cut(f, (size_t)at, (size_t)bp);
                insert(f, (size_t)at, packed.p, packed.n);
                put64(f->p + 200, body.n);
                put64(f->p + 224, packed.n);
                put64(f->p + 208, stateHash(body.p ? body.p : (const uint8_t*)"", body.n, 0));
            }
            free(out);
            free(body.p);
            free(packed.p);
        }
        break;
    case 7: { /* bytes put in or taken away, anywhere past the header */
        size_t where = HEADER_SIZE + below(f->n - HEADER_SIZE + 1), n = 1 + below(64);
        if (below(2)) insert(f, where, f->p + below(f->n > n ? f->n - n : 1), n < f->n ? n : 1);
        else cut(f, where, n);
        break;
    }
    case 8:
        f->n = below(f->n + 1);
        break;
    default:
        for (size_t k = f->n > HEADER_SIZE ? 1 + below(4) : 0; k; k--) f->p[HEADER_SIZE + below(f->n - HEADER_SIZE)] = (uint8_t)rnd64();
    }
    if (below(4)) mendFile(f);
}

/* The same input with memory running out in it, and with enough again. */
static void hunger(Bytes* in) {
    size_t at = below(below(2) ? 60 : 3000);
    uint8_t h[HUNGER] = {(uint8_t)at, (uint8_t)(at >> 8), (uint8_t)below(2)};
    if (!in->n || in->p[0] >= 'a') return;
    in->p[0] += 32;
    insert(in, 1, h, HUNGER);
}

#ifdef STATEFUZZ_LIBFUZZER
static void feed(Bytes* in) {
    if (in->n <= HUNGER || in->p[0] < 'a') return;
    in->p[0] -= 32;
    cut(in, 1, HUNGER);
}
#endif

/* One change to an input of any target. */
static void change(Bytes* in) {
    if (in->n < 2) return;
    Bytes part = {0};
    switch (in->p[0]) {
    case 'F':
        bytesAdd(&part, in->p + 1, in->n - 1);
        changeFile(&part);
        in->n = 1;
        break;
    case 'S':
        bytesAdd(&part, in->p + 1, in->n - 1);
        changeText(&part);
        in->n = 1;
        break;
    case 'P':
        bytesAdd(&part, in->p + 1, in->n - 1);
        if (part.n >= 16 && below(3) == 0) put64(part.p + 8, below(2) ? aNumber() : get64(part.p + 8) + below(17) - 8);
        else if (below(8) == 0) part.n = below(part.n + 1);
        else for (size_t k = 1 + below(4); k && part.n; k--) part.p[below(part.n)] = (uint8_t)rnd64();
        in->n = 1;
        break;
    case 'G':
        bytesAdd(&part, in->p + 1, in->n - 1);
        changeBody(&part, 0);
        in->n = 1;
        break;
    default: { /* 'C': the schema's text or the body */
        size_t tn = in->n > 6 ? get32(in->p + 2) : 0;
        int pair = in->p[1] - '0';
        if (in->n <= 6 || tn > in->n - 6 || pair < 0 || pair >= PAIRS) return;
        Bytes text = {0}, body = {0};
        bytesAdd(&text, in->p + 6, tn);
        bytesAdd(&body, in->p + 6 + tn, in->n - 6 - tn);
        if (below(2)) changeText(&text);
        else changeBody(&body, pairs[pair].writerBias);
        uint8_t size[4];
        put32(size, (uint32_t)text.n);
        bytesAdd(&part, size, 4);
        bytesAdd(&part, text.p, text.n);
        bytesAdd(&part, body.p, body.n);
        free(text.p);
        free(body.p);
        in->n = 2;
    }
    }
    bytesAdd(in, part.p, part.n);
    free(part.p);
}

/* ---- the seeds -------------------------------------------------------------------------------------------------- */

enum { SEEDS = 64, KEPT = 64 };
static Bytes seeds[SEEDS];
static int seedCount;

static Bytes* seedNew(char target) {
    ALWAYS(seedCount < SEEDS);
    bytesAdd(&seeds[seedCount], &target, 1);
    return &seeds[seedCount++];
}

static void seedConvert(int pair, const char* text, const Bytes* body) {
    Bytes* b = seedNew('C');
    uint8_t head[5] = {(uint8_t)('0' + pair)};
    put32(head + 1, (uint32_t)strlen(text));
    bytesAdd(b, head, 5);
    bytesAdd(b, text, strlen(text));
    bytesAdd(b, body->p, body->n);
}

static StateSchema* mustParse(const char* text, uint64_t bias) {
    char err[300] = "";
    StateSchema* s = text ? stateSchemaParseAt(text, strlen(text), bias, err, sizeof err) : NULL;
    if (!s) fprintf(stderr, "statefuzz: a seed's schema: %s\n", err);
    ALWAYS(s);
    return s;
}

/* The program's state as a writer whose image sat `bias` higher saved it: every address moved. */
static void programBody(Bytes* out, uint32_t type, uint64_t bias) {
    static ProgState st;
    progSound(&st, type);
    uint8_t* d = st.data;
    progPut(d + PTR, DATA + COUNTER, 8);
    progPut(d + FN, GAMEFN, 8);
    progPut(d + ANY, HEAP + BLOCK + 8, 8);
    progPut(d + NUMBER, SOUND + 40, 8);
    progPut(d + LINK, UINT64_C(0x0500000000000000) | (HEAP + BLOCK), 8);
    progPut(d + BOTH, DATA + COUNTER, 8);
    progPut(d + TEXT, CONSTANT, 8);
    progPut(d + ARG, 5, 8);
    progPut(d + MIXED, HEAP + BLOCK + 24, 8);
    progPut(d + CHOSEN, 2, 4);
    progPut(d + CHOSEN + 8, DATA + SPEED, 8);
    progPut(d + FLAGS, UINT64_C(0x00ABCDEF12345678), 8);
    progPut(d + SPEED, 0x3FC00000, 4);
    progPut(d + WORK, 7, 8);
    progPut(d + LAST, UINT64_C(0x0200000000000000) | (HEAP + BLOCK2), 8);
    uint8_t *b = st.heap + BLOCK, *second = st.heap + BLOCK2;
    if (type == PAIR) progPut(b + 8, DATA, 8), progPut(b + 24, THING, 8);
    if (type == PLAIN) progPut(b, DATA, 8), progPut(b + 32, HEAP + BLOCK2 + 4, 8);
    if (type == WORDS) progPut(b, HEAP + BLOCK2, 8), progPut(b + 8, 7, 8), progPut(b + 16, GAMEFN, 8);
    if (type == TAGS) progPut(b, UINT64_C(0x0400000000000000) | (HEAP + BLOCK + 8), 8), progPut(b + 8, UINT64_C(0x04FFFFFFFFFFFFFF), 8);
    if (type == PRIMS) progPut(b, UINT64_C(0x0300000000000000) | (HEAP + BLOCK2), 8), progPut(b + 24, UINT64_C(0x03FFFFFFFFFFFFFF), 8);
    if (type == LISTED) progPut(b, 2, 4), progPut(b + 8, DATA, 8), progPut(b + 16, HEAP + BLOCK2, 8);
    if (type == SAMPLES) progPut(b, 3, 4), progPut(b + 4, 100, 4), progPut(b + 8, 200, 4), progPut(b + 12, 300, 4);
    if (type == LONG) { /* one and what is left over, and in the second block the first two thirds of one */
        progPut(second - 4, LONG, 4);
        for (int i = 8; i < 64; i += 16) progPut(b + i, (uint64_t)(DATA + i), 8);
        progPut(second + 8, HEAP + BLOCK, 8), progPut(second + 24, THING, 8);
    }
    if (type == RANGED) progRange(&st, HEAP + BLOCK + 16, PAIR, 3), progPut(b + 24, DATA, 8), progPut(b + 56, SOUND, 8);
    progPut(st.queue + 8, DATA + COUNTER, 8);
    progPut(st.holder + 8, HEAP + BLOCK, 8);
    for (uint8_t* p = st.body; bias && p + 8 <= st.body + st.n; p++) { /* each aligned word of a chunk that is an address */
        int aligned = 0;
        const uint8_t* starts[] = {st.data, st.sound, st.heap, st.queue, st.holder};
        const size_t sizes[] = {DATA_SIZE, SOUND_SIZE, HEAP_SIZE, 32, 16};
        for (int i = 0; i < 5; i++) aligned |= p >= starts[i] && p < starts[i] + sizes[i] && (p - starts[i]) % 8 == 0;
        uint64_t v = aligned ? progGet(p) : 0, low = v & UINT64_C(0x00FFFFFFFFFFFFFF);
        if (low >= DATA && low <= PORTFN && !(low & 7)) progPut(p, v + bias, 8);
    }
    bytesAdd(out, st.body, st.n);
}

/* A state file made here, by statefile.h's words: header, picture, the exact moment, body, trailer. */
static void fileSeed(int thumb, int exact, int portable, const Bytes* body, uint32_t flags) {
    Bytes* f = seedNew('F');
    uint8_t head[HEADER_SIZE] = {0};
    Bytes picture = {0}, moment = {0}, packed = {0}, trailer = {0};
    memcpy(head, "XGSTATE", 8);
    put32(head + 8, STATE_FORMAT);
    put32(head + 12, HEADER_SIZE);
    memset(head + 16, 0x11, 16);
    memcpy(head + 32, "US", 3);
    put32(head + 36, 1);
    memcpy(head + 40, "SLUS_006.64", 12);
    put64(head + 64, 1700000000);
    put32(head + 72, 3661);
    put32(head + 80, 42);
    memcpy(head + 84, "Lahan", 6);
    memcpy(head + 240, "2026.12.24.0", 13);
    stored(&packed, body->p, body->n);
    put64(head + 200, body->n);
    put64(head + 208, stateHash(body->p, body->n, 0));
    put64(head + 224, packed.n);
    put32(head + 180, flags | (portable ? STATE_FLAG_PORTABLE : 0));
    if (exact) {
        uint8_t own[HEADER_SIZE], size[8];
        memcpy(own, head, HEADER_SIZE);
        put32(own + 180, 0);
        bytesAdd(&moment, "XGEXACT\0\1\0\0\0\0\0\0\0", 16);
        put64(size, HEADER_SIZE + packed.n);
        bytesAdd(&moment, size, 8);
        bytesAdd(&moment, own, HEADER_SIZE);
        bytesAdd(&moment, packed.p, packed.n);
        put64(size, moment.n + 8);
        bytesAdd(&moment, size, 8);
        put32(head + 180, get32(head + 180) | STATE_FLAG_EXACT);
    }
    if (thumb) {
        uint8_t raw[16 * 12 * 3];
        for (size_t i = 0; i < sizeof raw; i++) raw[i] = (uint8_t)(i / 7);
        picture.p = malloc(statePackBound(sizeof raw));
        ALWAYS(picture.p);
        picture.n = statePack(raw, sizeof raw, picture.p);
        put32(head + 192, 16);
        put32(head + 196, 12);
    }
    if (portable) {
        static const char* const texts[] = {"hello", "", "a longer string of the game's"};
        uint8_t w[8];
        bytesAdd(&trailer, "XGCANON\0\1\0\0\0\0\0\0\0", 16);
        bytesAdd(&trailer, w, 8);
        put64(w, UINT64_C(0x1122334455667788));
        bytesAdd(&trailer, w, 8);
        put32(w, 5);
        put32(w + 4, 3);
        bytesAdd(&trailer, w, 8);
        for (int i = 0; i < 3; i++) {
            put64(w, 0x2000 + 16 * (uint64_t)i);
            bytesAdd(&trailer, w, 8);
            put32(w, (uint32_t)strlen(texts[i]));
            bytesAdd(&trailer, w, 4);
            bytesAdd(&trailer, texts[i], strlen(texts[i]));
        }
        put64(trailer.p + 16, trailer.n + 8 - 24);
        put64(w, stateHash(trailer.p, trailer.n, 0));
        bytesAdd(&trailer, w, 8);
    }
    put32(head + 216, (uint32_t)(picture.n + moment.n));
    bytesAdd(f, head, HEADER_SIZE);
    bytesAdd(f, picture.p, picture.n);
    bytesAdd(f, moment.p, moment.n);
    bytesAdd(f, packed.p, packed.n);
    bytesAdd(f, trailer.p, trailer.n);
    free(picture.p);
    free(moment.p);
    free(packed.p);
    free(trailer.p);
}

static void signedFileSeed(int embedSchema, int withMac, const Bytes* body, const char* schemaJson) {
    Bytes* f = seedNew('F');
    Bytes packed = {0}, picture = {0}, trailer = {0}, schemaPacked = {0};
    uint8_t head[HEADER_SIZE] = {0};
    uint8_t seed[32], sk[64], pk[32], schemaDigest[STATE_MAC_SIZE] = {0};
    memset(seed, embedSchema ? 0x41 : 0x42, sizeof seed);
    crypto_ed25519_key_pair(sk, pk, seed);

    packed.p = malloc(statePackBound(body->n));
    ALWAYS(packed.p);
    packed.n = statePack(body->p, body->n, packed.p);

    if (embedSchema && schemaJson != NULL) {
        size_t slen = strlen(schemaJson);
        stateDigest((const uint8_t*)schemaJson, slen, schemaDigest);
        uint8_t* tmp = NULL;
        size_t tmpLen = 0;
        ALWAYS(stateSchemaPack((const uint8_t*)schemaJson, slen, &tmp, &tmpLen));
        bytesAdd(&schemaPacked, tmp, tmpLen);
        free(tmp);
    } else if (schemaJson != NULL) {
        stateDigest((const uint8_t*)schemaJson, strlen(schemaJson), schemaDigest);
    }

    memcpy(head, "XGSTATE\0", 8);
    put32(head + 8, STATE_FORMAT);
    put32(head + 12, HEADER_SIZE);
    memcpy(head + 32, "US", 2);
    put32(head + 36, 1);
    put64(head + 200, body->n);
    put64(head + 208, stateHash(body->p, body->n, 0));
    put64(head + 224, packed.n);
    put32(head + 180, STATE_FLAG_PORTABLE | STATE_FLAG_SIGNED);
    snprintf((char*)(head + 240), 16, "2026.12.26.0");

    uint8_t rawThumb[16 * 12 * 3];
    for (size_t i = 0; i < sizeof rawThumb; i++) rawThumb[i] = (uint8_t)(i * 3);
    picture.p = malloc(statePackBound(sizeof rawThumb));
    ALWAYS(picture.p);
    picture.n = statePack(rawThumb, sizeof rawThumb, picture.p);
    put32(head + 192, 16);
    put32(head + 196, 12);

    uint8_t w[8];
    bytesAdd(&trailer, "XGCANON\0\1\0\0\0\0\0\0\0", 16);
    bytesAdd(&trailer, w, 8);
    put64(w, schemaJson ? stateHash(schemaJson, strlen(schemaJson), 0) : UINT64_C(0x1122334455667788));
    bytesAdd(&trailer, w, 8);
    put32(w, 5);
    put32(w + 4, 0);
    bytesAdd(&trailer, w, 8);
    put64(trailer.p + 16, trailer.n + 8 - 24);
    put64(w, stateHash(trailer.p, trailer.n, 0));
    bytesAdd(&trailer, w, 8);

    size_t signSize = 88 + schemaPacked.n + 64 + 8;
    size_t macSize = withMac ? 56 : 0;
    put32(head + 216, (uint32_t)(picture.n + signSize + macSize));

    size_t baseOff = f->n;
    bytesAdd(f, head, HEADER_SIZE);
    bytesAdd(f, picture.p, picture.n);
    uint8_t sh[88] = {0};
    memcpy(sh, "XGSIGN\0\0", 8);
    put32(sh + 8, 1);
    put32(sh + 12, STATE_DEVICE_LINUX);
    memcpy(sh + 16, pk, 32);
    memcpy(sh + 48, schemaDigest, 32);
    put64(sh + 80, schemaPacked.n);
    bytesAdd(f, sh, 88);
    bytesAdd(f, schemaPacked.p, schemaPacked.n);
    size_t sigOff = f->n;
    uint8_t sigFoot[72] = {0};
    put64(sigFoot + 64, signSize);
    bytesAdd(f, sigFoot, 72);
    if (withMac) {
        uint8_t macSec[56] = {0};
        memcpy(macSec, "XGMAC\0\0\0", 8);
        put32(macSec + 8, 1);
        put64(macSec + 48, 56);
        bytesAdd(f, macSec, 56);
    }
    bytesAdd(f, packed.p, packed.n);
    bytesAdd(f, trailer.p, trailer.n);

    uint8_t fileDigest[STATE_MAC_SIZE], msg[28 + STATE_MAC_SIZE];
    stateDigest(f->p + baseOff, f->n - baseOff, fileDigest);
    memcpy(msg, "xenogears-pc shared state 1", 28);
    memcpy(msg + 28, fileDigest, STATE_MAC_SIZE);
    crypto_ed25519_sign(f->p + sigOff, sk, msg, sizeof msg);

    free(picture.p);
    free(packed.p);
    free(trailer.p);
    free(schemaPacked.p);
}

#define WRITER_BIAS UINT64_C(0x7F0000000000)

static void makeSeeds(void) {
    static const uint32_t types[] = {PAIR, WORDS, TAGS, PRIMS, LISTED, SAMPLES, LONG, PLAIN, RANGED};
    char* program = progSchemaJson(progLists);
    char* a = schemaText(0, 0);
    char* b = schemaText(SHIFT, 1);
    char* before = rulesSchema(0, NULL);
    char* after = rulesSchema(1, NULL);
    HOLD(program && a && b && before && after);

    pairs[0] = (Pair){a, 0, {0}, mustParse(b, 0), {0}, 0};
    stateBody(&pairs[0].writerBody, 0, 5);
    stateBody(&pairs[0].readerBody, 1, 0);
    pairs[1] = (Pair){before, 0, {0}, mustParse(after, 0), {0}, 0};
    rulesBody(&pairs[1].writerBody, 0, 1, 7, 3);
    rulesBody(&pairs[1].readerBody, 1, 0, 0, 0);
    pairs[2] = (Pair){after, 0, {0}, mustParse(before, 0), {0}, 0};
    rulesBody(&pairs[2].writerBody, 1, 7, 6, 3);
    rulesBody(&pairs[2].readerBody, 0, 0, 0, 0);
    pairs[PROGRAM_PAIR] = (Pair){program, WRITER_BIAS, {0}, progSchema(progLists), {0}, 1};
    HOLD(pairs[PROGRAM_PAIR].reader);
    programBody(&pairs[PROGRAM_PAIR].writerBody, PAIR, WRITER_BIAS);
    programBody(&pairs[PROGRAM_PAIR].readerBody, PAIR, 0);
    pairs[4] = (Pair){a, 0, {0}, mustParse(program, 0), {0}, 1}; /* another program's state altogether */
    stateBody(&pairs[4].writerBody, 0, 5);
    programBody(&pairs[4].readerBody, WORDS, 0);

    memcpy(readerText, "hello", 6);
    static StateRoSegment segments[2] = {{CONSTANT, CONSTANT + CONSTANT_SIZE, readerText, sizeof readerText},
                                         {0x2000 + SHIFT, 0x2100 + SHIFT, readerText, sizeof readerText}};
    readerStrings[0] = stateRoStringsNew(&segments[0], 1);
    readerStrings[1] = stateRoStringsNew(&segments[1], 1);
    HOLD(readerStrings[0] && readerStrings[1]);

    for (int i = 0; i < PAIRS; i++) seedConvert(i, pairs[i].writerText, &pairs[i].writerBody);
    for (size_t i = 0; i < sizeof types / sizeof types[0]; i++) {
        Bytes moved = {0};
        programBody(&moved, types[i], WRITER_BIAS);
        seedConvert(PROGRAM_PAIR, program, &moved);
        free(moved.p);
        programBody(seedNew('G'), types[i], 0);
    }
    const char* texts[] = {program, a, b, before, after};
    for (int i = 0; i < 5; i++) {
        bytesAdd(seedNew('S'), texts[i], strlen(texts[i]));
        Bytes* p = seedNew('P');
        uint8_t head[16];
        uint8_t* packed = malloc(statePackBound(strlen(texts[i])));
        ALWAYS(packed);
        memcpy(head, "XGSCHEMA", 8);
        put64(head + 8, strlen(texts[i]));
        bytesAdd(p, head, 16);
        bytesAdd(p, packed, statePack((const uint8_t*)texts[i], strlen(texts[i]), packed));
        free(packed);
    }
    Bytes wide = {0}, small = {0}; /* a body with a wide picture's chunks, the exact ones in one of them */
    uint8_t four[4] = {1, 2, 3, 4}, some[24] = {0};
    chunk(&small, "wide.wd.head", some, 24);
    chunk(&small, "wide.wide.columns", four, 4);
    chunk(&wide, "mem.main.data", some, 24);
    chunk(&wide, "wide.wd.head", four, 4);
    chunk(&wide, "wide.full", small.p, (uint32_t)small.n);
    chunk(&wide, "vram.pixels", some, 16);
    fileSeed(0, 0, 0, &pairs[0].writerBody, 0);
    fileSeed(1, 0, 1, &pairs[PROGRAM_PAIR].writerBody, 0);
    fileSeed(1, 1, 1, &pairs[0].writerBody, 0);
    fileSeed(1, 0, 1, &wide, STATE_FLAG_WIDE_FULL);
    signedFileSeed(0, 1, &pairs[0].writerBody, a);
    signedFileSeed(1, 0, &pairs[PROGRAM_PAIR].writerBody, program);

    /* Additional sound seeds covering 2-block sound arena, WORDS/TAGS ranges, stackless chunks,
     * and a 32 MiB 0-field struct schema so mutations exercise those paths directly. */
    {
        static ProgState st;
        /* 2-block sound arena (G at bias 0, C at WRITER_BIAS) */
        for (int moved = 0; moved < 2; moved++) {
            uint64_t bias = moved ? WRITER_BIAS : 0;
            progSound(&st, PAIR);
            progPut(st.sound + 8, SOUND + 80, 8);
            progPut(st.sound + 16, SOUND + 96, 8);
            progPut(st.sound + 96 + 8, SOUND + 160, 8);
            progPut(st.sound + 96 + 16, 0, 8);
            if (bias) {
                const uint8_t* starts[] = {st.data, st.sound, st.heap, st.queue, st.holder};
                const size_t sizes[] = {DATA_SIZE, SOUND_SIZE, HEAP_SIZE, 32, 16};
                for (uint8_t* p = st.body; p + 8 <= st.body + st.n; p++) {
                    int aligned = 0;
                    for (int i = 0; i < 5; i++) aligned |= p >= starts[i] && p < starts[i] + sizes[i] && (p - starts[i]) % 8 == 0;
                    uint64_t v = aligned ? progGet(p) : 0, low = v & UINT64_C(0x00FFFFFFFFFFFFFF);
                    if (low >= DATA && low <= PORTFN && !(low & 7)) progPut(p, v + bias, 8);
                }
            }
            Bytes b2 = {0};
            bytesAdd(&b2, st.body, st.n);
            if (!moved) bytesAdd(seedNew('G'), b2.p, b2.n);
            else seedConvert(PROGRAM_PAIR, program, &b2);
            free(b2.p);
        }

        /* RANGED with WORDS and TAGS (G at bias 0, C at WRITER_BIAS) */
        for (int moved = 0; moved < 2; moved++) {
            uint64_t bias = moved ? WRITER_BIAS : 0;
            progSound(&st, RANGED);
            progRange(&st, HEAP + BLOCK, WORDS, 2);
            progRange(&st, HEAP + BLOCK + 32, TAGS, 2);
            progPut(st.heap + BLOCK, DATA, 8);
            progPut(st.heap + BLOCK + 32, UINT64_C(0x04FFFFFFFFFFFFFF), 8);
            if (bias) {
                const uint8_t* starts[] = {st.data, st.sound, st.heap, st.queue, st.holder};
                const size_t sizes[] = {DATA_SIZE, SOUND_SIZE, HEAP_SIZE, 32, 16};
                for (uint8_t* p = st.body; p + 8 <= st.body + st.n; p++) {
                    int aligned = 0;
                    for (int i = 0; i < 5; i++) aligned |= p >= starts[i] && p < starts[i] + sizes[i] && (p - starts[i]) % 8 == 0;
                    uint64_t v = aligned ? progGet(p) : 0, low = v & UINT64_C(0x00FFFFFFFFFFFFFF);
                    if (low >= DATA && low <= PORTFN && !(low & 7)) progPut(p, v + bias, 8);
                }
            }
            Bytes br = {0};
            bytesAdd(&br, st.body, st.n);
            if (!moved) bytesAdd(seedNew('G'), br.p, br.n);
            else seedConvert(PROGRAM_PAIR, program, &br);
            free(br.p);
        }

        /* a cut block, Pairs behind it (G at bias 0, C at WRITER_BIAS) */
        for (int moved = 0; moved < 2; moved++) {
            uint64_t bias = moved ? WRITER_BIAS : 0;
            const int heads[] = {BLOCK, CUT_PAIRS, CUT_REST};
            progSound(&st, RANGED);
            progCut(&st, 0, 0);
            for (int i = 0; i < 3; i++) progPut(st.heap + heads[i] - 16, progGet(st.heap + heads[i] - 16) + bias, 8);
            progPut(st.heap + CUT_PAIRS + 8, HEAP + CUT_PAIRS + 16 + bias, 8);
            progPut(st.heap + CUT_PAIRS + 24, DATA + COUNTER + bias, 8);
            progPut(st.data + PTR, HEAP + CUT_PAIRS + bias, 8);
            progPut(st.data + FIRST, HEAP + BLOCK + bias, 8);
            progPut(st.sound + 8, SOUND + 32 + 48 + bias, 8);
            Bytes cut = {0};
            bytesAdd(&cut, st.body, st.n);
            if (!moved) bytesAdd(seedNew('G'), cut.p, cut.n);
            else seedConvert(PROGRAM_PAIR, program, &cut);
            free(cut.p);
        }

        progSound(&st, PAIR);
        uint8_t* sp = progChunk(&st, "mem.stack.sp", 8);
        progPut(sp, 0, 8);
        (void)progChunk(&st, "mem.stack", 0);
        bytesAdd(seedNew('G'), st.body, st.n);

        static const char hugeStruct[] =
            "{\"version\": \"us\", \"sections\": {\"main.data\": [4096, 4112]},"
            " \"types\": {\"10\": {\"k\": \"struct\", \"size\": 33554432, \"name\": \"Huge\", \"fields\": []}},"
            " \"variables\": [{\"name\": \"v\", \"addr\": 4096, \"size\": 16, \"module\": \"main\", \"section\": \"data\", \"tid\": \"10\"}]}";
        bytesAdd(seedNew('S'), hugeStruct, sizeof hugeStruct - 1);
    }

    free(wide.p);
    free(small.p);
    free(b);
}

/* Hostile regression inputs that must be refused or sanitized without ASan/UBSan or promise failures. */
static void runRegressions(void) {
    /* RANGED with negative WORDS and TAGS counts */
    {
        static ProgState st;
        progSound(&st, RANGED);
        progRange(&st, HEAP + BLOCK, WORDS, -1);
        progRange(&st, HEAP + BLOCK + 16, TAGS, -100);
        Bytes g = {0};
        bytesAdd(&g, "G", 1);
        bytesAdd(&g, st.body, st.n);
        (void)run(g.p, g.n);
        free(g.p);
    }
    /* out-of-order 2-block sound arena with shrinking Block 0 */
    {
        static ProgState st;
        progSound(&st, PAIR);
        progPut(st.sound + 8, SOUND + 128, 8);
        progPut(st.sound + 16, SOUND + 32, 8);
        progPut(st.sound + 32 + 8, SOUND + 80, 8);
        progPut(st.sound + 32 + 16, 0, 8);
        Bytes g = {0};
        bytesAdd(&g, "G", 1);
        bytesAdd(&g, st.body, st.n);
        ALWAYS(!run(g.p, g.n));
        free(g.p);
    }
    /* bp wrap-around */
    for (int i = 0; i < seedCount; i++) {
        if (seeds[i].p[0] != 'F' || seeds[i].n < 1 + HEADER_SIZE) continue;
        Bytes f = {0};
        bytesAdd(&f, seeds[i].p, seeds[i].n);
        put64(f.p + 1 + 224, UINT64_MAX - 100);
        ALWAYS(!run(f.p, f.n));
        free(f.p);
        break;
    }
    /* 32 MiB 0-field struct, wrapping variable, wrapping ro symbol, zero-rebasing bias */
    {
        static const char* const badSchemas[] = {
            "{\"types\": {\"x\": {\"k\": \"int\", \"size\": 4}}, \"variables\": [{\"name\": \"a\", \"addr\": -16, \"size\": 32, \"tid\": \"x\"}]}",
            "{\"ro\": [[-32, -1, 0]], \"symbols\": [[\"wrap\", -8, 16, \"r\"]]}",
        };
        for (size_t i = 0; i < sizeof badSchemas / sizeof badSchemas[0]; i++) {
            Bytes s = {0};
            bytesAdd(&s, "S", 1);
            bytesAdd(&s, badSchemas[i], strlen(badSchemas[i]));
            (void)run(s.p, s.n);
            free(s.p);
        }
    }
    /* adjacent unsaved static THING + 4 and stackless with live stack */
    {
        static ProgState st;
        progSound(&st, PAIR);
        progPut(st.data + PTR, THING + 4, 8);
        Bytes g = {0};
        bytesAdd(&g, "G", 1);
        bytesAdd(&g, st.body, st.n);
        ALWAYS(run(g.p, g.n)); /* guard clears THING + 4 and programHolds verifies it */
        free(g.p);

        progSound(&st, PAIR);
        uint8_t* sp = progChunk(&st, "mem.stack.sp", 8);
        progPut(sp, STACK + 0x800, 8);
        Bytes gs = {0};
        bytesAdd(&gs, "G", 1);
        bytesAdd(&gs, st.body, st.n);
        ALWAYS(!run(gs.p, gs.n)); /* stackless guard must refuse non-zero mem.stack.sp */
        free(gs.p);
    }
}

/* The first seeds must be accepted as they are: else the campaign would test refusals alone. */
static void prepare(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    setenv("XG_STATE_KEY", "none", 1); /* (a key for this run: no file of the user's is read or made) */
    makeSeeds();
}

#ifdef STATEFUZZ_LIBFUZZER

size_t LLVMFuzzerMutate(uint8_t* data, size_t size, size_t maxSize);

int LLVMFuzzerInitialize(int* argc, char*** argv) {
    (void)argc;
    (void)argv;
    prepare();
    return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    run(data, size);
    return 0;
}

size_t LLVMFuzzerCustomMutator(uint8_t* data, size_t size, size_t maxSize, unsigned int seed) {
    rngState = seed;
    if (size < 2 || !memchr(targets, data[0] & ~32, sizeof targets - 1)) {
        const Bytes* s = &seeds[below((size_t)seedCount)];
        size = s->n < maxSize ? s->n : maxSize;
        memcpy(data, s->p, size);
        return size;
    }
    if (below(5) == 0) return 1 + LLVMFuzzerMutate(data + 1, size - 1, maxSize - 1);
    Bytes in = {0};
    bytesAdd(&in, data, size);
    feed(&in);
    for (size_t k = 1 + below(3); k; k--) change(&in);
    if (below(8) == 0) hunger(&in);
    if (in.n <= maxSize) {
        size = in.n;
        memcpy(data, in.p, size);
    }
    free(in.p);
    return size;
}

#else

static int replay(int argc, char** argv) {
    saysWhy = 1;
    for (int i = 2; i < argc; i++) {
        size_t n;
        uint8_t* d = readFile(argv[i], &n);
        if (!d) {
            fprintf(stderr, "statefuzz: cannot read %s\n", argv[i]);
            return 2;
        }
        printf("%s: %s\n", argv[i], run(d, n) ? "accepted" : "refused");
        free(d);
    }
    return 0;
}

static int writeSeeds(const char* dir) {
    for (int i = 0; i < seedCount; i++) {
        char path[1100];
        snprintf(path, sizeof path, "%s/%c-%02d", dir, seeds[i].p[0], i);
        FILE* f = fopen(path, "wb");
        if (!f || fwrite(seeds[i].p, 1, seeds[i].n, f) != seeds[i].n || fclose(f) != 0) {
            fprintf(stderr, "statefuzz: cannot write %s\n", path);
            return 2;
        }
    }
    printf("%d seeds in %s\n", seedCount, dir);
    return 0;
}

/* The deliberate faults of the harness itself (7 and 8 are in runConvert and runGuard). */
static void control(void) {
    if (theControl == 1) {
        uint8_t* p = malloc(seeds[0].n);
        memcpy(p, seeds[0].p, seeds[0].n);
        printf("%d\n", p[seeds[0].n]);
        free(p);
    } else if (theControl == 2) {
        volatile int big = INT32_MAX;
        big = big + 1;
    } else if (theControl == 3) {
        abort();
    } else if (theControl == 4) {
        HOLD(run(seeds[0].p, 1));
    } else if (theControl == 5) {
        void* volatile lost = malloc(100);
        lost = NULL;
        (void)lost;
    } else if (theControl == 6) {
        for (volatile int forever = 1; forever;) {
        }
    }
}

int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: statefuzz SEED ITERATIONS REPRO [CONTROL] | replay FILE... | seeds DIR\n");
        return 2;
    }
    prepare();
    if (strcmp(argv[1], "replay") == 0) return replay(argc, argv);
    if (strcmp(argv[1], "seeds") == 0) return writeSeeds(argv[2]);
    __sanitizer_set_death_callback(onDeath);
    reproPath = argc > 3 ? argv[3] : NULL;
    theControl = argc > 4 ? atoi(argv[4]) : 0;
    rngState = strtoull(argv[1], NULL, 0);
    long iterations = strtol(argv[2], NULL, 10);
    for (int i = 0; i < seedCount; i++) {
        curIn = seeds[i].p;
        curN = seeds[i].n;
        HOLD(run(seeds[i].p, seeds[i].n)); /* each seed is a sound one */
    }
    runRegressions();
    control();
    static Bytes kept[sizeof targets - 1][KEPT]; /* what came of the seeds and was still accepted */
    static int keptCount[sizeof targets - 1];
    for (long i = 0; i < iterations; i++) {
        /* a conversion most often: it does the most with what it is given */
        int t = (int)(memchr(targets, "FFPSCCCCGG"[below(10)], sizeof targets - 1) - (const void*)targets);
        const Bytes* from;
        if (keptCount[t] && below(2)) {
            from = &kept[t][below((size_t)keptCount[t])];
        } else {
            do from = &seeds[below((size_t)seedCount)];
            while (from->p[0] != targets[t]);
        }
        Bytes in = {0};
        bytesAdd(&in, from->p, from->n);
        for (size_t k = 1 + below(below(4) ? 3 : 16); k; k--) change(&in);
        int hungry = below(6) == 0;
        if (hungry) hunger(&in);
        if (in.n < (1u << 20) && run(in.p, in.n) && !hungry && below(4) == 0) {
            int k = keptCount[t] < KEPT ? keptCount[t]++ : (int)below(KEPT);
            free(kept[t][k].p);
            kept[t][k] = in;
        } else {
            free(in.p);
        }
    }
    for (int t = 0; t < (int)sizeof targets - 1; t++) {
        printf("  %c: %llu inputs, %llu accepted\n", targets[t], inputs[t], accepted[t]);
        for (int k = 0; k < keptCount[t]; k++) free(kept[t][k].p);
        if (iterations >= 10000) HOLD(accepted[t] >= 20 && accepted[t] < inputs[t]);
    }
    for (int i = 0; i < seedCount; i++) free(seeds[i].p);
    for (int i = 0; i < PAIRS; i++) {
        stateSchemaFree(pairs[i].reader);
        free(pairs[i].writerBody.p);
        free(pairs[i].readerBody.p);
        if (i != 4) free(pairs[i].writerText); /* (4's is 0's) */
    }
    stateRoStringsFree(readerStrings[0]);
    stateRoStringsFree(readerStrings[1]);
    printf("statefuzz: PASS\n");
    return 0;
}

#endif
