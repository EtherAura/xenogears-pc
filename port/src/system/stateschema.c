/*
 * The state schema in C (stateschema.h). Each index is built as
 * tools/statecanon.py's Schema builds it, with the same orders and the same
 * first-or-last rules where two entries meet, so the C converter and the
 * reference decide alike.
 */

#ifndef _WIN32
#define _GNU_SOURCE 1 /* O_CLOEXEC, O_NOFOLLOW (fcntl.h) */
#endif
#include "stateschema.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "json.h"
#include "statecodec.h"

/* ---- an arena for the strings and arrays -------------------------------------------------------- */

/* Total memory one schema's arena may claim: far above any real schema (~10 MB). */
#define ST_MAX_ARENA ((size_t)128u << 20)

typedef struct Chunk {
    struct Chunk* next;
    size_t used, size;
    char data[];
} Chunk;

static void* arenaAlloc(Chunk** arena, size_t* arenaBytes, size_t n) {
    if (n > ST_MAX_ARENA - 15) {
        return NULL;
    }
    n = (n + 15) & ~(size_t)15;
    Chunk* c = *arena;
    if (!c || c->used + n > c->size) {
        size_t size = n > (1u << 20) ? n : (1u << 20);
        if (size > ST_MAX_ARENA || size > ST_MAX_ARENA - *arenaBytes) {
            return NULL;
        }
        Chunk* fresh = malloc(sizeof *fresh + size);
        if (!fresh) {
            return NULL;
        }
        *arenaBytes += size;
        fresh->next = c;
        fresh->used = 0;
        fresh->size = size;
        *arena = fresh;
        c = fresh;
    }
    void* p = c->data + c->used;
    c->used += n;
    memset(p, 0, n);
    return p;
}

/* As long as a schema's names may be (the longest today is under 700 bytes): each is hashed at every lookup. */
#define ST_MAX_NAME 4096

/* ---- maps: strings or integers to an index ------------------------------------------------------ */

typedef struct {
    uint64_t* keys;     /* integer keys (or a string's hash) */
    const char** names; /* string keys, NULL for an integer map */
    int32_t* values;
    uint32_t cap;       /* a power of two; 0 empty */
    uint32_t used;
} Map;

static uint64_t mix(uint64_t k) {
    k ^= k >> 33;
    k *= 0xff51afd7ed558ccdull;
    k ^= k >> 33;
    return k;
}

/* Where a key's search starts depends on where the map is in memory too, which nobody who writes a schema knows:
 * none can be made whose keys all start in one place (each lookup would then walk them all). */
static uint64_t mapSalt(const Map* m) { return mix((uint64_t)(uintptr_t)m); }

static uint32_t mapStart(const Map* m, uint64_t key, uint32_t cap) {
    return (uint32_t)mix(key ^ mapSalt(m)) & (cap - 1);
}

static uint64_t hashOn(uint64_t h, const char* s) {
    for (; *s; s++) {
        h = (h ^ (uint8_t)*s) * 1099511628211ull;
    }
    return h;
}

static uint64_t hashString(const Map* m, const char* s) {
    return hashOn(1469598103934665603ull ^ mapSalt(m), s);
}

static int mapGrow(Map* m, int strings) {
    uint32_t cap = m->cap ? m->cap * 2 : 64;
    uint64_t* keys = calloc(cap, sizeof *keys);
    const char** names = strings ? calloc(cap, sizeof *names) : NULL;
    int32_t* values = malloc(cap * sizeof *values);
    if (!keys || (strings && !names) || !values) {
        free(keys);
        free(names);
        free(values);
        return 0;
    }
    for (uint32_t i = 0; i < cap; i++) {
        values[i] = ST_NONE;
    }
    for (uint32_t i = 0; i < m->cap; i++) {
        if (m->values[i] == ST_NONE) {
            continue;
        }
        uint32_t j = mapStart(m, m->keys[i], cap);
        while (values[j] != ST_NONE) {
            j = (j + 1) & (cap - 1);
        }
        keys[j] = m->keys[i];
        if (strings) {
            names[j] = m->names[i];
        }
        values[j] = m->values[i];
    }
    free(m->keys);
    free(m->names);
    free(m->values);
    m->keys = keys;
    m->names = names;
    m->values = values;
    m->cap = cap;
    return 1;
}

/* The slot of key (empty or holding it). */
static uint32_t mapSlot(const Map* m, uint64_t key, const char* name) {
    uint32_t j = mapStart(m, key, m->cap);
    while (m->values[j] != ST_NONE) {
        if (m->keys[j] == key && (!name || strcmp(m->names[j], name) == 0)) {
            break;
        }
        j = (j + 1) & (m->cap - 1);
    }
    return j;
}

/* overwrite: 1 replaces a present key's value (a Python assignment), 0 keeps it (setdefault) */
static int mapPut(Map* m, uint64_t key, const char* name, int32_t value, int overwrite) {
    if ((m->used + 1) * 4 > m->cap * 3 && !mapGrow(m, name != NULL)) {
        return 0;
    }
    uint32_t j = mapSlot(m, key, name);
    if (m->values[j] == ST_NONE) {
        m->keys[j] = key;
        if (name) {
            m->names[j] = name;
        }
        m->values[j] = value;
        m->used++;
    } else if (overwrite) {
        m->values[j] = value;
    }
    return 1;
}

static int32_t mapGet(const Map* m, uint64_t key, const char* name) {
    if (!m->cap) {
        return ST_NONE;
    }
    return m->values[mapSlot(m, key, name)];
}

static int putName(Map* m, const char* name, int32_t value, int overwrite) {
    return mapPut(m, hashString(m, name), name, value, overwrite);
}

static int32_t getName(const Map* m, const char* name) {
    return mapGet(m, hashString(m, name), name);
}

/* The value of the key "a\nb" of a map of strings. (No key is made for it: a lookup that ran out of memory would
 * say there is none.) */
static int32_t getPair(const Map* m, const char* a, const char* b) {
    uint64_t key = hashOn(hashOn(hashString(m, a), "\n"), b);
    size_t n = strlen(a);
    for (uint32_t j = m->cap ? mapStart(m, key, m->cap) : 0; m->cap && m->values[j] != ST_NONE; j = (j + 1) & (m->cap - 1)) {
        if (m->keys[j] == key && strncmp(m->names[j], a, n) == 0 && m->names[j][n] == '\n' &&
            strcmp(m->names[j] + n + 1, b) == 0) {
            return m->values[j];
        }
    }
    return ST_NONE;
}

static void mapFree(Map* m) {
    free(m->keys);
    free(m->names);
    free(m->values);
    memset(m, 0, sizeof *m);
}

/* ---- the schema --------------------------------------------------------------------------------- */

typedef struct {
    uint64_t addr;
    int32_t names;     /* first in textNames */
    int32_t nameCount;
} TextSyms;

struct StateSchema {
    Chunk* arena;
    size_t arenaBytes;
    uint64_t bias;    /* added to every address the JSON gives (stateSchemaParseAt) */
    int badBias;      /* bias moved a non-zero link address to 0 */
    int lost;         /* a string of it could not be kept (keepString) */
    const char* version;
    int portable;            /* whether states may convert to or from this build ("portable"; absent: 1) */
    const char* portableWhy; /* why not ("portable_why"), "" otherwise */
    const char* exe;
    const char* imageId; /* "image": {"id"}: the image's identity in hex, "" if none */
    StType* types;
    int32_t typeCount;
    Map typeByTid;
    Map typeNames;    /* type_names: name -> type */
    const char** tidName; /* per type: statecanon tid_name, NULL if none */
    StVar* vars;
    uint64_t* varReach; /* the furthest address a variable up to each one holds: how far back one can hold an address */
    int32_t varCount;
    Map varById, varByName, varPlatform; /* the last keyed by "file\nname" */
    StRange* scratch;
    int32_t scratchCount;
    StFunc* funcs;
    int32_t funcCount;
    Map funcByAddr;   /* the last function at an address (statecanon funcs) */
    Map funcById;     /* identity and "fn:name" -> address index in funcAddrs */
    uint64_t* funcIdAddr;
    int32_t funcIdCount;
    Map retailByName; /* name -> function index (the last of a name) */
    StSymbol* symbols;
    int32_t symbolCount;
    Map symAddr;      /* name -> symbol index (the first) */
    StSymbol** byAddr; /* the symAddr entries sorted by (address, name): symbol_at */
    int32_t byAddrCount;
    TextSyms* text;   /* code addresses with their names, sorted by address */
    int32_t textCount;
    const char** textNames;
    Map textByAddr;
    StRange* roNamed; /* sorted (lo, hi, name) */
    int32_t roNamedCount;
    uint64_t (*ro)[3]; /* lo, hi, file offset */
    int32_t roCount;
    StRange* sections;
    int32_t sectionCount;
    StRange* regions;
    int32_t regionCount;
    StRange* parts;   /* name, and the file in lo as a pointer */
    const char** partFiles;
    const char*** partMore; /* "part_more": each part's other files, NULL after the last (statecanon part_more) */
    int32_t partCount;
    StHeapType* heapTypes;
    int32_t heapTypeCount;
    Map heapByHash;
    StCounted* counted;
    int32_t countedCount;
    Map countedByType, countedByName;
    StUnion* unions;
    int32_t unionCount;
    Map unionByType, unionByName;
    Map fnByRetail;  /* a retail address -> the function index with it, FN_AMBIGUOUS where several addresses have it */
    int64_t rulesLanguage, revision;
    StRule* rules;
    int32_t ruleCount;
    int64_t signatures; /* the format of its "sig"s (ST_SIG_FORMAT), 0: a schema from before them */
    const char** symbolSigs; /* "symbol_sigs": the signatures of code known by its symbols alone */
    Map symbolSigByName;
    uint64_t* stateFns; /* "state_functions", sorted: the functions a state's pointers may name; NULL: any */
    int32_t stateFnCount;
    uint64_t (*constants)[2]; /* "constants": the constant data they may name (lo, hi); NULL: ro's */
    int32_t constantCount;
};

#define FN_AMBIGUOUS (-2)

static int kindOf(const char* k) {
    static const char* const names[] = {"struct", "union", "int", "float", "ptr", "arr", "otag", "addr", "scratch"};
    for (int i = 0; i < (int)(sizeof names / sizeof names[0]); i++) {
        if (strcmp(k, names[i]) == 0) {
            return i;
        }
    }
    return ST_UNKNOWN;
}

static int64_t intOr(const JsonDoc* d, JsonRef obj, const char* key, int64_t none) {
    JsonRef r = jsonGet(d, obj, key);
    int t = jsonType(d, r);
    return t == JSON_INT || t == JSON_REAL ? jsonInt(d, r) : none;
}

/* Add the load bias to a link address; moving a non-zero address to 0 is refused in spansFit. */
static uint64_t rebaseAddr(StateSchema* s, uint64_t raw) {
    uint64_t a = raw + s->bias;
    if (s->bias != 0 && raw != 0 && a == 0) {
        s->badBias = 1;
    }
    return a;
}

/* A copy of text in the schema's memory; NULL, and the schema refused at the end of its parse, when it is longer than
 * a name may be or memory ran out: what it lacks would read as what it never said. */
static const char* keepString(StateSchema* s, const char* text) {
    size_t n = strlen(text) + 1;
    char* p = n <= ST_MAX_NAME ? arenaAlloc(&s->arena, &s->arenaBytes, n) : NULL;
    if (!p) {
        s->lost = 1;
        return NULL;
    }
    return memcpy(p, text, n);
}

/* obj's string by that key, NULL where it has none. */
static const char* stringOr(StateSchema* s, const JsonDoc* d, JsonRef obj, const char* key) {
    JsonRef r = jsonGet(d, obj, key);
    return jsonType(d, r) == JSON_STRING ? keepString(s, jsonString(d, r)) : NULL;
}

static int32_t typeRef(const StateSchema* s, const JsonDoc* d, JsonRef obj, const char* key) {
    JsonRef r = jsonGet(d, obj, key);
    return jsonType(d, r) == JSON_STRING ? getName(&s->typeByTid, jsonString(d, r)) : ST_NONE;
}

/* The largest type size, array count, field offset or bitfield start (in bits) a schema may give: 32 MiB, twice
 * the largest the generator writes today (tools/state_schema.py: 16 MiB sizes and counts), small enough that a size
 * times a count fits int64_t and a bit position fits int32_t. */
#define ST_MAX_EXTENT ((int64_t)32 << 20)
#define ST_MAX_FIELDS (1 << 12)
#define ST_MAX_RO (1 << 12)

/* A type's or field's number read as intOr reads it, or refused (*bad set, err naming the type and the field,
 * if any) when it is below 0 or above hi: checked on the int64_t value (a real past int64's range clamped to it),
 * before any narrower cast. */
static int64_t rangedOr(const JsonDoc* d, JsonRef obj, const char* key, int64_t hi, const StType* t, const char* field,
                        int* bad, char* err, size_t errSize) {
    int64_t v = intOr(d, obj, key, 0);
    if (!*bad && (v < 0 || v > hi)) {
        *bad = 1;
        if (err && errSize) {
            int named = t->name && t->name[0];
            snprintf(err, errSize, "type %s%s%s%s%s%s: %s %lld outside 0..%lld", t->tid, named ? " (" : "",
                     named ? t->name : "", named ? ")" : "", field ? " field " : "", field ? field : "", key,
                     (long long)v, (long long)hi);
        }
    }
    return v;
}

/* 1 loaded; 0 refused (*bad set, err says why) or out of memory. */
static int loadTypes(StateSchema* s, const JsonDoc* d, JsonRef types, int* bad, char* err, size_t errSize) {
    s->typeCount = jsonCount(d, types);
    s->types = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)s->typeCount * sizeof *s->types + 1);
    if (!s->types) return 0;
    int32_t i = 0;
    for (JsonRef r = jsonFirst(d, types); r != JSON_NONE; r = jsonNext(d, r), i++) {
        s->types[i].tid = keepString(s, jsonKey(d, r));
        if (!s->types[i].tid || !putName(&s->typeByTid, s->types[i].tid, i, 1)) return 0;
    }
    i = 0;
    for (JsonRef r = jsonFirst(d, types); r != JSON_NONE; r = jsonNext(d, r), i++) {
        StType* t = &s->types[i];
        JsonRef k = jsonGet(d, r, "k");
        t->kind = (uint8_t)kindOf(jsonString(d, k));
        const char* name = stringOr(s, d, r, "name");
        t->name = name ? name : "";
        t->size = rangedOr(d, r, "size", ST_MAX_EXTENT, t, NULL, bad, err, errSize);
        t->isSigned = jsonType(d, jsonGet(d, r, "signed")) == JSON_TRUE;
        t->fn = jsonType(d, jsonGet(d, r, "fn")) == JSON_TRUE;
        t->sig = stringOr(s, d, r, "sig");
        t->to = typeRef(s, d, r, "to");
        t->of = typeRef(s, d, r, "of");
        t->n = rangedOr(d, r, "n", ST_MAX_EXTENT, t, NULL, bad, err, errSize);
        /* MinGW can also describe the same aliases as base integer types in
         * individual compilation units, including inside saved structs. */
        if (t->kind == ST_INT && t->size == 8) {
            if (strcmp(t->name, "OTag") == 0) {
                t->kind = ST_OTAG;
            } else if (strcmp(t->name, "uptr") == 0 || strcmp(t->name, "sptr") == 0) {
                t->kind = ST_ADDR;
            }
        }
        JsonRef fields = jsonGet(d, r, "fields");
        if (jsonType(d, fields) == JSON_ARRAY) {
            t->fieldCount = jsonCount(d, fields);
            if (t->fieldCount > ST_MAX_FIELDS) {
                *bad = 1;
                if (err && errSize) {
                    snprintf(err, errSize, "type %s: %ld fields, more than %d", t->tid, (long)t->fieldCount, ST_MAX_FIELDS);
                }
                return 0;
            }
            t->fields = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)t->fieldCount * sizeof *t->fields + 1);
            if (!t->fields) return 0;
            int32_t j = 0;
            for (JsonRef f = jsonFirst(d, fields); f != JSON_NONE; f = jsonNext(d, f), j++) {
                StField* sf = &t->fields[j];
                const char* fname = stringOr(s, d, f, "name");
                sf->name = fname ? fname : "";
                sf->off = rangedOr(d, f, "off", ST_MAX_EXTENT, t, sf->name, bad, err, errSize);
                sf->type = typeRef(s, d, f, "type");
                sf->retail = intOr(d, f, "retail", ST_NO_RETAIL);
                if (sf->retail < 0 || sf->retail > ST_MAX_EXTENT) sf->retail = ST_NO_RETAIL;
                sf->bits = (int32_t)rangedOr(d, f, "bits", 64, t, sf->name, bad, err, errSize);
                sf->bit = (int32_t)rangedOr(d, f, "bit", ST_MAX_EXTENT, t, sf->name, bad, err, errSize);
            }
        }
        if (*bad) return 0;
    }
    return 1;
}

/* The lists the schema parser keeps and the converter searches: as long as each may be, several times what the
 * largest schema has. */
static int listsFit(const JsonDoc* d, JsonRef root, char* err, size_t errSize) {
    static const struct {
        const char* key;
        int32_t most;
    } lists[] = {
        {"types", 1 << 17},       {"type_names", 1 << 17},  {"variables", 1 << 16},
        {"functions", 1 << 17},   {"symbols", 1 << 18},     {"sections", 1 << 10},
        {"regions", 1 << 6},      {"ro", ST_MAX_RO},        {"constants", 1 << 12},
        {"parts", 1 << 10},       {"heap_types", 1 << 14},  {"counted", 1 << 12},
        {"unions", 1 << 12},      {"symbol_sigs", 1 << 17}, {"state_functions", 1 << 17},
    };
    for (size_t i = 0; i < sizeof lists / sizeof lists[0]; i++) {
        int32_t n = jsonCount(d, jsonGet(d, root, lists[i].key));
        if (n <= lists[i].most) continue;
        if (err && errSize) snprintf(err, errSize, "%ld %s, more than %ld", (long)n, lists[i].key, (long)lists[i].most);
        return 0;
    }
    JsonRef rules = jsonGet(d, root, "rules");
    if (jsonType(d, rules) == JSON_OBJECT) {
        int32_t n = jsonCount(d, jsonGet(d, rules, "list"));
        if (n > (1 << 14)) {
            if (err && errSize) snprintf(err, errSize, "%ld rules.list, more than %ld", (long)n, (long)(1 << 14));
            return 0;
        }
    }
    return 1;
}

/* How deep types may hold types by value (today 11): the converter follows them on the C stack. */
#define ST_MAX_NEST 64

/* The by-value edge k of type t (a struct's or union's field, an array's element; a pointer's target is not one),
 * ST_NONE where there is none or it names no type; *more set while there could be another after it. */
static int32_t byValueEdge(const StType* t, int32_t k, int* more) {
    *more = 0;
    if (t->kind == ST_ARR) return k == 0 ? t->of : ST_NONE;
    if ((t->kind == ST_STRUCT || t->kind == ST_UNION) && k < t->fieldCount) {
        *more = 1;
        return t->fields[k].type;
    }
    return ST_NONE;
}

/* A type that contains itself by value, or types nested past ST_MAX_NEST, by an explicit depth-first walk (which
 * the C stack bounds not): its index, ST_NONE where there is none; -2 out of memory. A real C type does neither,
 * but a damaged schema could, and the converter's walks recurse through such a type without end. */
static int32_t typeCycle(const StateSchema* s) {
    if (s->typeCount <= 0) return ST_NONE;
    uint8_t* mark = calloc((size_t)s->typeCount, 1); /* 0 unvisited, 1 on the walk, else 1 + how deep it nests */
    int32_t(*stack)[2] = malloc((size_t)s->typeCount * sizeof *stack); /* a type, its next edge */
    int32_t found = ST_NONE;
    if (!mark || !stack) found = -2;
    for (int32_t root = 0; found == ST_NONE && root < s->typeCount; root++) {
        if (mark[root]) continue;
        int32_t depth = 0;
        stack[depth][0] = root;
        stack[depth++][1] = 0;
        mark[root] = 1;
        while (depth && found == ST_NONE) {
            int32_t t = stack[depth - 1][0], k = stack[depth - 1][1]++, more;
            int32_t to = byValueEdge(&s->types[t], k, &more);
            if (to == ST_NONE || to < 0 || to >= s->typeCount) {
                if (!more) {
                    int nest = 1;
                    for (int32_t i = 0; (to = byValueEdge(&s->types[t], i, &more)) != ST_NONE || more; i++) {
                        if (to >= 0 && to < s->typeCount && mark[to] > nest) nest = mark[to];
                    }
                    if (nest > ST_MAX_NEST) found = t;
                    mark[t] = (uint8_t)(1 + nest);
                    depth--;
                }
            } else if (mark[to] == 1) {
                found = to;
            } else if (mark[to] == 0) {
                mark[to] = 1; /* each type is on the walk once at most: typeCount entries suffice */
                stack[depth][0] = to;
                stack[depth++][1] = 0;
            }
        }
    }
    free(mark);
    free(stack);
    return found;
}

typedef struct {
    const char* name;
    int32_t type;
} NamedType;

static int byTypeName(const void* a, const void* b) {
    return strcmp(((const NamedType*)a)->name, ((const NamedType*)b)->name);
}

/* type_names, and tid_name: for name, t in sorted(type_names.items()): the type's own name wins,
 * else the first name in that order */
static int loadTypeNames(StateSchema* s, const JsonDoc* d, JsonRef names) {
    int32_t n = jsonCount(d, names);
    s->tidName = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)s->typeCount * sizeof *s->tidName + 1);
    if (!s->tidName) return 0;
    NamedType* rows = malloc((size_t)(n ? n : 1) * sizeof *rows);
    if (!rows) return 0;
    int32_t m = 0;
    for (JsonRef r = jsonFirst(d, names); r != JSON_NONE; r = jsonNext(d, r)) {
        const char* name = keepString(s, jsonKey(d, r));
        int32_t t = jsonType(d, r) == JSON_STRING ? getName(&s->typeByTid, jsonString(d, r)) : ST_NONE;
        if (!name || (t != ST_NONE && !putName(&s->typeNames, name, t, 1))) {
            free(rows);
            return 0;
        }
        rows[m].name = name;
        rows[m].type = t;
        m++;
    }
    /* by name (the keys are unique; Python's order by code point is strcmp's on UTF-8) */
    qsort(rows, (size_t)m, sizeof *rows, byTypeName);
    for (int32_t i = 0; i < m; i++) {
        int32_t t = rows[i].type;
        if (t == ST_NONE) {
            continue;
        }
        if (strcmp(s->types[t].name, rows[i].name) == 0 || s->tidName[t] == NULL) {
            s->tidName[t] = rows[i].name;
        }
    }
    free(rows);
    return 1;
}

static int byAddrVar(const void* a, const void* b) {
    const StVar* x = a;
    const StVar* y = b;
    return (x->addr > y->addr) - (x->addr < y->addr);
}

/* A key in the schema's memory; NULL when it ran out. */
static char* formatVarKey(StateSchema* s, const char* format, ...) {
    va_list args;
    va_start(args, format);
    int n = vsnprintf(NULL, 0, format, args);
    va_end(args);
    char* key = n < 0 ? NULL : arenaAlloc(&s->arena, &s->arenaBytes, (size_t)n + 1);
    if (!key) return NULL;
    va_start(args, format);
    int written = vsnprintf(key, (size_t)n + 1, format, args);
    va_end(args);
    return written == n ? key : NULL;
}

/* How many bytes a variable holds an address in: its size, one at least. */
static uint64_t varSpan(const StVar* v) { return v->size > 1 ? (uint64_t)v->size : 1; }

static int loadVars(StateSchema* s, const JsonDoc* d, JsonRef vars) {
    int32_t n = jsonCount(d, vars);
    StVar* all = calloc((size_t)(n ? n : 1), sizeof *all);
    Map seen = {0};
    if (!all) return 0;
    int32_t m = 0;
    for (JsonRef r = jsonFirst(d, vars); r != JSON_NONE; r = jsonNext(d, r)) {
        JsonRef tid = jsonGet(d, r, "tid");
        if (jsonType(d, tid) != JSON_STRING || !jsonString(d, tid)[0]) {
            continue;
        }
        StVar v = {0};
        v.name = stringOr(s, d, r, "name");
        v.addr = rebaseAddr(s, (uint64_t)intOr(d, r, "addr", 0));
        v.size = intOr(d, r, "size", 0);
        v.module = stringOr(s, d, r, "module");
        v.section = stringOr(s, d, r, "section");
        v.retail = intOr(d, r, "retail", ST_NO_RETAIL);
        v.platform = stringOr(s, d, r, "platform");
        v.type = getName(&s->typeByTid, jsonString(d, tid));
        v.isConst = jsonType(d, jsonGet(d, r, "const")) == JSON_TRUE;
        if (!v.name) v.name = "";
        int32_t at = mapGet(&seen, v.addr, NULL);
        if (at == ST_NONE) {
            all[m] = v;
            if (!mapPut(&seen, v.addr, NULL, m, 1)) {
                mapFree(&seen);
                free(all);
                return 0;
            }
            m++;
        } else if (v.size > all[at].size) {
            all[at] = v; /* the larger one of an address */
        }
    }
    mapFree(&seen);
    qsort(all, (size_t)m, sizeof *all, byAddrVar);
    s->vars = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)m * sizeof *s->vars + 1);
    if (!s->vars) {
        free(all);
        return 0;
    }
    memcpy(s->vars, all, (size_t)m * sizeof *all);
    free(all);
    s->varCount = m;
    s->varReach = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)m * sizeof *s->varReach + 1);
    if (!s->varReach) return 0;
    for (int32_t i = 0; i < m; i++) {
        uint64_t last = s->vars[i].addr + (varSpan(&s->vars[i]) - 1);
        if (last < s->vars[i].addr) last = UINT64_MAX;
        s->varReach[i] = i && s->varReach[i - 1] > last ? s->varReach[i - 1] : last;
    }
    Map taken = {0};
    for (int32_t i = 0; i < m; i++) {
        StVar* v = &s->vars[i];
        if (v->module) {
            if (v->retail != ST_NO_RETAIL) {
                v->id = formatVarKey(s, "%s:%08llx", v->module, (unsigned long long)v->retail);
            } else {
                v->id = formatVarKey(s, "%s:pc:%s", v->module, v->name);
            }
        } else {
            v->id = formatVarKey(s, "pc:%s:%s", v->platform ? v->platform : "None", v->name);
        }
        if (v->id && getName(&taken, v->id) != ST_NONE) { /* an alias at one retail address */
            v->id = formatVarKey(s, "%s:%s", v->id, v->name);
        }
        if (!v->id || !putName(&taken, v->id, i, 1) || !putName(&s->varById, v->id, i, 1) ||
            !putName(&s->varByName, v->name, i, 0)) {
            mapFree(&taken);
            return 0;
        }
        if (v->platform) {
            const char* key = formatVarKey(s, "%s\n%s", v->platform, v->name);
            if (!key || !putName(&s->varPlatform, key, i, 1)) {
                mapFree(&taken);
                return 0;
            }
        }
    }
    mapFree(&taken);
    /* scratch64 variables (through arrays) */
    s->scratch = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)m * sizeof *s->scratch + 1);
    if (!s->scratch) return 0;
    for (int32_t i = 0; i < m; i++) {
        int32_t t = s->vars[i].type;
        for (int depth = 0; t != ST_NONE && s->types[t].kind == ST_ARR && depth < 64; depth++) {
            t = s->types[t].of; /* (bounded: a damaged schema could loop) */
        }
        if (t != ST_NONE && s->types[t].kind == ST_SCRATCH) {
            s->scratch[s->scratchCount].lo = s->vars[i].addr;
            s->scratch[s->scratchCount].hi = s->vars[i].addr + (uint64_t)s->vars[i].size;
            s->scratchCount++;
        }
    }
    return 1;
}

static void funcIdentity(const char* name, int64_t retail, char* out, size_t size) {
    if (retail != ST_NO_RETAIL) {
        snprintf(out, size, "fn:%08llx:%s", (unsigned long long)retail, name);
    } else {
        snprintf(out, size, "fn:%s", name);
    }
}

static int putFuncId(StateSchema* s, const char* id, uint64_t addr) {
    if (getName(&s->funcById, id) != ST_NONE) {
        return 1; /* setdefault: the first */
    }
    const char* key = keepString(s, id);
    if (!key) return 0;
    s->funcIdAddr[s->funcIdCount] = addr;
    if (!putName(&s->funcById, key, s->funcIdCount, 0)) return 0;
    s->funcIdCount++;
    return 1;
}

static int loadFuncs(StateSchema* s, const JsonDoc* d, JsonRef funcs) {
    int32_t n = jsonCount(d, funcs);
    s->funcs = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)n * sizeof *s->funcs + 1);
    s->funcIdAddr = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)n * 2 * sizeof *s->funcIdAddr + 1);
    if (!s->funcs || !s->funcIdAddr) return 0;
    char buf[512];
    int32_t i = 0;
    for (JsonRef r = jsonFirst(d, funcs); r != JSON_NONE; r = jsonNext(d, r), i++) {
        StFunc* f = &s->funcs[i];
        const char* name = stringOr(s, d, r, "name");
        f->name = name ? name : "";
        f->addr = rebaseAddr(s, (uint64_t)intOr(d, r, "addr", 0));
        f->retail = intOr(d, r, "retail", ST_NO_RETAIL);
        f->sig = stringOr(s, d, r, "sig");
        funcIdentity(f->name, f->retail, buf, sizeof buf);
        f->id = keepString(s, buf);
        if (!f->id || !mapPut(&s->funcByAddr, f->addr, NULL, i, 1) || !putName(&s->retailByName, f->name, i, 1)) {
            return 0;
        }
        if (!putFuncId(s, f->id, f->addr)) return 0;
        snprintf(buf, sizeof buf, "fn:%s", f->name);
        if (!putFuncId(s, buf, f->addr)) return 0;
        if (f->retail != ST_NO_RETAIL) { /* statecanon fn_by_retail: one address, else none */
            int32_t k = mapGet(&s->fnByRetail, (uint64_t)f->retail, NULL);
            if (k == ST_NONE) {
                if (!mapPut(&s->fnByRetail, (uint64_t)f->retail, NULL, i, 0)) return 0;
            } else if (k != FN_AMBIGUOUS && s->funcs[k].addr != f->addr) {
                if (!mapPut(&s->fnByRetail, (uint64_t)f->retail, NULL, FN_AMBIGUOUS, 1)) return 0;
            }
        }
    }
    s->funcCount = n;
    return 1;
}

static int64_t retailOfName(const StateSchema* s, const char* name) {
    int32_t i = getName(&s->retailByName, name);
    return i == ST_NONE ? ST_NO_RETAIL : s->funcs[i].retail;
}

static int bySymbolAddrName(const void* a, const void* b) {
    const StSymbol* x = *(StSymbol* const*)a;
    const StSymbol* y = *(StSymbol* const*)b;
    if (x->addr != y->addr) return (x->addr > y->addr) - (x->addr < y->addr);
    return strcmp(x->name, y->name);
}

static int byRange(const void* a, const void* b) {
    const StRange* x = a;
    const StRange* y = b;
    if (x->lo != y->lo) return (x->lo > y->lo) - (x->lo < y->lo);
    if (x->hi != y->hi) return (x->hi > y->hi) - (x->hi < y->hi);
    return strcmp(x->name, y->name);
}

/* text_syms' names: those with a retail address first, then by name */
typedef struct {
    const char* name;
    int noRetail;
} TextName;

static int byRetailThenName(const void* a, const void* b) {
    const TextName* x = a;
    const TextName* y = b;
    if (x->noRetail != y->noRetail) return x->noRetail - y->noRetail;
    return strcmp(x->name, y->name);
}

static int startsWith(const char* s, const char* p) {
    return strncmp(s, p, strlen(p)) == 0;
}

static int loadSymbols(StateSchema* s, const JsonDoc* d, JsonRef syms) {
    int32_t n = jsonCount(d, syms);
    s->symbols = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)n * sizeof *s->symbols + 1);
    s->byAddr = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)n * sizeof *s->byAddr + 1);
    s->roNamed = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)n * sizeof *s->roNamed + 1);
    s->text = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)n * sizeof *s->text + 1);
    s->textNames = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)n * sizeof *s->textNames + 1);
    if (!s->symbols || !s->byAddr || !s->roNamed || !s->text || !s->textNames) return 0;
    int32_t i = 0;
    for (JsonRef r = jsonFirst(d, syms); r != JSON_NONE; r = jsonNext(d, r), i++) {
        StSymbol* y = &s->symbols[i];
        JsonRef e = jsonFirst(d, r);
        y->name = keepString(s, jsonString(d, e));
        e = jsonNext(d, e);
        y->addr = rebaseAddr(s, (uint64_t)jsonInt(d, e));
        e = jsonNext(d, e);
        y->size = (uint64_t)jsonInt(d, e);
        e = jsonNext(d, e);
        y->kind = jsonString(d, e)[0];
        if (!y->name) return 0;
        if (getName(&s->symAddr, y->name) == ST_NONE) {
            if (!putName(&s->symAddr, y->name, i, 0)) return 0;
            s->byAddr[s->byAddrCount++] = y;
        }
    }
    s->symbolCount = n;
    /* text names by address, in the symbols' order, then each address's sorted */
    int32_t* count = calloc((size_t)(n ? n : 1), sizeof *count);
    if (!count) return 0;
    for (i = 0; i < n; i++) {
        StSymbol* y = &s->symbols[i];
        if (y->kind == 't' || y->kind == 'T' || y->kind == 'w' || y->kind == 'W') {
            int32_t t = mapGet(&s->textByAddr, y->addr, NULL);
            if (t == ST_NONE) {
                t = s->textCount++;
                s->text[t].addr = y->addr;
                if (!mapPut(&s->textByAddr, y->addr, NULL, t, 1)) {
                    free(count);
                    return 0;
                }
            }
            count[t]++;
        } else if ((y->kind == 'r' || y->kind == 'R') && y->size && !startsWith(y->name, ".L") &&
                   !startsWith(y->name, "xgsrc_")) {
            StRange* c = &s->roNamed[s->roNamedCount++];
            c->name = y->name;
            c->lo = y->addr;
            c->hi = y->addr + y->size;
        }
    }
    int32_t at = 0;
    for (int32_t t = 0; t < s->textCount; t++) {
        s->text[t].names = at;
        at += count[t];
        count[t] = 0;
    }
    for (i = 0; i < n; i++) {
        StSymbol* y = &s->symbols[i];
        if (y->kind == 't' || y->kind == 'T' || y->kind == 'w' || y->kind == 'W') {
            int32_t t = mapGet(&s->textByAddr, y->addr, NULL);
            s->textNames[s->text[t].names + count[t]++] = y->name;
        }
    }
    TextName* names = malloc((size_t)(n ? n : 1) * sizeof *names);
    if (!names) {
        free(count);
        return 0;
    }
    for (int32_t t = 0; t < s->textCount; t++) {
        s->text[t].nameCount = count[t];
        const char** row = s->textNames + s->text[t].names;
        for (int32_t k = 0; k < count[t]; k++) {
            names[k].name = row[k];
            names[k].noRetail = retailOfName(s, row[k]) == ST_NO_RETAIL;
        }
        qsort(names, (size_t)count[t], sizeof *names, byRetailThenName);
        for (int32_t k = 0; k < count[t]; k++) {
            row[k] = names[k].name;
        }
    }
    free(names);
    free(count);
    qsort(s->byAddr, (size_t)s->byAddrCount, sizeof *s->byAddr, bySymbolAddrName);
    qsort(s->roNamed, (size_t)s->roNamedCount, sizeof *s->roNamed, byRange);
    return 1;
}

static int loadRanges(StateSchema* s, const JsonDoc* d, JsonRef obj, StRange** out, int32_t* count) {
    int32_t n = jsonCount(d, obj);
    *out = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)n * sizeof **out + 1);
    if (!*out) return 0;
    int32_t i = 0;
    for (JsonRef r = jsonFirst(d, obj); r != JSON_NONE; r = jsonNext(d, r), i++) {
        JsonRef e = jsonFirst(d, r);
        (*out)[i].name = keepString(s, jsonKey(d, r));
        (*out)[i].lo = rebaseAddr(s, (uint64_t)jsonInt(d, e));
        (*out)[i].hi = rebaseAddr(s, (uint64_t)jsonInt(d, jsonNext(d, e)));
        if (!(*out)[i].name) return 0;
    }
    *count = n;
    return 1;
}

static int loadHeapTypes(StateSchema* s, const JsonDoc* d, JsonRef obj, int* bad, char* err, size_t errSize) {
    int32_t n = jsonCount(d, obj);
    s->heapTypes = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)n * sizeof *s->heapTypes + 1);
    if (!s->heapTypes) return 0;
    int32_t i = 0;
    for (JsonRef r = jsonFirst(d, obj); r != JSON_NONE; r = jsonNext(d, r), i++) {
        StHeapType* h = &s->heapTypes[i];
        const char* key = jsonKey(d, r);
        const char* digits = key;
        while (*digits == '0') digits++;
        size_t len = strspn(digits, "0123456789abcdefABCDEF");
        if (!*key || digits[len] || len > 8) {
            *bad = 1;
            if (err && errSize) {
                snprintf(err, errSize, "heap_types key '%s' is not a 32-bit hex hash", key);
            }
            return 0;
        }
        h->hash = (uint32_t)strtoul(key, NULL, 16);
        h->name = stringOr(s, d, r, "name");
        h->type = ST_NONE;
        JsonRef spec = jsonGet(d, r, "spec");
        if (jsonType(d, spec) == JSON_OBJECT) {
            h->spec = ST_SPEC_TYPE;
            h->type = typeRef(s, d, spec, "tid");
            h->one = jsonType(d, jsonGet(d, spec, "one")) == JSON_TRUE;
        } else if (jsonType(d, spec) == JSON_STRING) {
            const char* k = jsonString(d, spec);
            h->spec = strcmp(k, "prims") == 0 ? ST_SPEC_PRIMS : strcmp(k, "ptrs") == 0 ? ST_SPEC_PTRS
                    : strcmp(k, "otags") == 0 ? ST_SPEC_OTAGS : ST_SPEC_NONE;
        } else {
            h->spec = ST_SPEC_NONE;
            /* Older MinGW schemas kept the allocation's type name but emitted
             * a null spec when DWARF described the typedef as a plain integer. */
            const char* name = h->name ? h->name : "";
            if (strcmp(name, "uptr") == 0 || strcmp(name, "sptr") == 0 ||
                strcmp(name, "uptr[1]") == 0 || strcmp(name, "sptr[1]") == 0) {
                h->spec = ST_SPEC_PTRS;
            } else if (strcmp(name, "OTag") == 0 || strcmp(name, "OTag[1]") == 0) {
                h->spec = ST_SPEC_OTAGS;
            }
        }
        if (!mapPut(&s->heapByHash, h->hash, NULL, i, 1)) return 0;
    }
    s->heapTypeCount = n;
    return 1;
}

static int loadCounted(StateSchema* s, const JsonDoc* d, JsonRef obj) {
    int32_t n = jsonCount(d, obj);
    s->counted = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)n * sizeof *s->counted + 1);
    if (!s->counted) return 0;
    int32_t i = 0;
    for (JsonRef r = jsonFirst(d, obj); r != JSON_NONE; r = jsonNext(d, r), i++) {
        StCounted* c = &s->counted[i];
        c->type = getName(&s->typeByTid, jsonKey(d, r));
        c->name = stringOr(s, d, r, "name");
        c->array = stringOr(s, d, r, "array");
        c->count = stringOr(s, d, r, "count");
        c->extra = intOr(d, r, "extra", 0);
        if (c->extra < -ST_MAX_EXTENT || c->extra > ST_MAX_EXTENT) c->extra = 0;
        const char* tid = keepString(s, jsonKey(d, r));
        if (!c->name || !c->array || !tid || !putName(&s->countedByType, tid, i, 1) ||
            !putName(&s->countedByName, c->name, i, 1)) {
            return 0;
        }
    }
    s->countedCount = n;
    return 1;
}

static int loadUnions(StateSchema* s, const JsonDoc* d, JsonRef obj) {
    int32_t n = jsonCount(d, obj);
    s->unions = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)n * sizeof *s->unions + 1);
    if (!s->unions) return 0;
    int32_t i = 0;
    for (JsonRef r = jsonFirst(d, obj); r != JSON_NONE; r = jsonNext(d, r), i++) {
        StUnion* u = &s->unions[i];
        u->type = getName(&s->typeByTid, jsonKey(d, r));
        u->name = stringOr(s, d, r, "name");
        u->member = stringOr(s, d, r, "member");
        u->selector = stringOr(s, d, r, "selector");
        JsonRef views = jsonGet(d, r, "views");
        u->viewCount = jsonCount(d, views);
        u->views = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)u->viewCount * sizeof *u->views + 1);
        if (!u->name || !u->views) return 0;
        int32_t j = 0;
        for (JsonRef v = jsonFirst(d, views); v != JSON_NONE; v = jsonNext(d, v), j++) {
            u->views[j] = keepString(s, jsonString(d, v));
            if (!u->views[j]) return 0;
        }
        const char* tid = keepString(s, jsonKey(d, r));
        if (!tid || !putName(&s->unionByType, tid, i, 1) || !putName(&s->unionByName, u->name, i, 1)) {
            return 0;
        }
    }
    s->unionCount = n;
    return 1;
}

static int isType(const JsonDoc* d, JsonRef r, int type) { return r != JSON_NONE && jsonType(d, r) == type; }

/* A JSON array of strings (statecanon rule_target's strs), copied into *out; 0 if it is not one. */
static int stringList(StateSchema* s, const JsonDoc* d, JsonRef r, const char*** out, int32_t* n) {
    if (!isType(d, r, JSON_ARRAY)) return 0;
    for (JsonRef e = jsonFirst(d, r); e != JSON_NONE; e = jsonNext(d, e)) {
        if (jsonType(d, e) != JSON_STRING) return 0;
    }
    *n = jsonCount(d, r);
    *out = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)*n * sizeof **out + 1);
    if (!*out) return -1;
    int32_t i = 0;
    for (JsonRef e = jsonFirst(d, r); e != JSON_NONE; e = jsonNext(d, e), i++) {
        (*out)[i] = keepString(s, jsonString(d, e));
        if (!(*out)[i]) return -1;
    }
    return 1;
}

/* One rule as statecanon rule_target reads it: readable or not. 0 when memory ran out. */
static int loadRule(StateSchema* s, const JsonDoc* d, JsonRef r, StRule* out) {
    static const char* const kinds[] = {"was", "values", "reset", "removed", "default", "hashes"};
    static const char* const keys[] = {"field", "var", "typename", "tag", "fn", "fields", "vars"};
    /* RULE_TARGETS: each kind's keys, in the order a rule's first present one is taken */
    static const int order[6][6] = {{ST_ON_FIELD, ST_ON_VAR, ST_ON_TYPENAME, ST_ON_TAG, ST_ON_FN, -1},
                                    {ST_ON_FIELD, ST_ON_VAR, -1},
                                    {ST_ON_FIELD, ST_ON_VAR, -1},
                                    {ST_ON_VARS, ST_ON_FIELDS, -1},
                                    {ST_ON_VAR, ST_ON_FIELD, -1},
                                    {ST_ON_FIELD, -1}};
    memset(out, 0, sizeof *out);
    out->at = stringOr(s, d, r, "at");
    if (!isType(d, r, JSON_OBJECT)) return 1;
    JsonRef k = jsonGet(d, r, "kind");
    out->kind = -1;
    for (int i = 0; i < 6 && isType(d, k, JSON_STRING); i++) {
        if (strcmp(jsonString(d, k), kinds[i]) == 0) out->kind = i;
    }
    if (out->kind < 0) return 1;
    if (out->kind != ST_RULE_DEFAULT && out->kind != ST_RULE_HASHES) {
        JsonRef rev = jsonGet(d, r, "rev");
        if (!isType(d, rev, JSON_INT)) return 1;
        out->rev = jsonInt(d, rev);
    }
    JsonRef target = JSON_NONE;
    out->on = -1;
    for (int i = 0; order[out->kind][i] >= 0; i++) {
        target = jsonGet(d, r, keys[order[out->kind][i]]);
        if (target != JSON_NONE) {
            out->on = order[out->kind][i];
            break;
        }
    }
    if (out->on < 0) return 1;
    if (out->on == ST_ON_FIELDS || out->on == ST_ON_VARS) {
        int ok = stringList(s, d, target, &out->names, &out->nameCount);
        if (ok <= 0) return ok < 0 ? 0 : 1;
    } else {
        if (!isType(d, target, JSON_STRING)) return 1;
        out->name = keepString(s, jsonString(d, target));
        if (!out->name) return 0;
    }
    if (out->on == ST_ON_FIELD || out->on == ST_ON_FIELDS) {
        int ok = stringList(s, d, jsonGet(d, r, "tids"), &out->tids, &out->tidCount);
        if (ok <= 0) return ok < 0 ? 0 : 1;
        out->types = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)out->tidCount * sizeof *out->types + 1);
        if (!out->types) return 0;
        for (int32_t i = 0; i < out->tidCount; i++) out->types[i] = getName(&s->typeByTid, out->tids[i]);
    }
    if (out->kind == ST_RULE_WAS) {
        JsonRef old = jsonGet(d, r, "old");
        if (!isType(d, old, JSON_STRING)) return 1;
        out->old = keepString(s, jsonString(d, old));
        if (!out->old) return 0;
    }
    if (out->kind == ST_RULE_VALUES) {
        JsonRef map = jsonGet(d, r, "map");
        if (!isType(d, map, JSON_ARRAY)) return 1;
        for (JsonRef e = jsonFirst(d, map); e != JSON_NONE; e = jsonNext(d, e)) {
            JsonRef a = jsonFirst(d, e);
            JsonRef b = a == JSON_NONE ? JSON_NONE : jsonNext(d, a);
            if (!isType(d, e, JSON_ARRAY) || jsonCount(d, e) != 2 || !isType(d, a, JSON_INT) || !isType(d, b, JSON_INT)) {
                return 1;
            }
        }
        out->mapCount = jsonCount(d, map);
        out->map = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)out->mapCount * sizeof *out->map + 1);
        if (!out->map) return 0;
        int32_t i = 0;
        for (JsonRef e = jsonFirst(d, map); e != JSON_NONE; e = jsonNext(d, e), i++) {
            JsonRef a = jsonFirst(d, e);
            out->map[i][0] = jsonInt(d, a);
            out->map[i][1] = jsonInt(d, jsonNext(d, a));
        }
    }
    if (out->kind == ST_RULE_REMOVED || out->kind == ST_RULE_DEFAULT) {
        JsonRef v = jsonGet(d, r, "value");
        if (!isType(d, v, JSON_INT)) return 1;
        out->value = jsonInt(d, v);
    }
    out->readable = 1;
    return 1;
}

/* "rules": {"language", "revision", "list"}; absent (a schema from before rules): revision 0, none. */
static int loadRules(StateSchema* s, const JsonDoc* d, JsonRef obj) {
    s->rulesLanguage = 0;
    s->revision = 0;
    if (!isType(d, obj, JSON_OBJECT)) return 1;
    JsonRef lang = jsonGet(d, obj, "language"), rev = jsonGet(d, obj, "revision"), list = jsonGet(d, obj, "list");
    if (isType(d, lang, JSON_INT)) s->rulesLanguage = jsonInt(d, lang);
    if (isType(d, rev, JSON_INT)) s->revision = jsonInt(d, rev);
    if (!isType(d, list, JSON_ARRAY)) return 1;
    int32_t n = jsonCount(d, list);
    s->rules = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)n * sizeof *s->rules + 1);
    if (!s->rules) return 0;
    int32_t i = 0;
    for (JsonRef r = jsonFirst(d, list); r != JSON_NONE; r = jsonNext(d, r), i++) {
        if (!loadRule(s, d, r, &s->rules[i])) return 0;
    }
    s->ruleCount = n;
    return 1;
}

/* "symbol_sigs": {symbol name: signature} of code known by its symbols alone; absent before signatures. */
static int loadSymbolSigs(StateSchema* s, const JsonDoc* d, JsonRef obj) {
    int32_t n = jsonType(d, obj) == JSON_OBJECT ? jsonCount(d, obj) : 0;
    s->symbolSigs = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)n * sizeof *s->symbolSigs + 1);
    if (!s->symbolSigs) return 0;
    int32_t k = 0;
    for (JsonRef r = n ? jsonFirst(d, obj) : JSON_NONE; r != JSON_NONE; r = jsonNext(d, r)) {
        if (jsonType(d, r) != JSON_STRING) continue; /* (statecanon sigs_at: a string, or none) */
        const char* name = keepString(s, jsonKey(d, r));
        s->symbolSigs[k] = keepString(s, jsonString(d, r));
        if (!name || !s->symbolSigs[k] || !putName(&s->symbolSigByName, name, k, 1)) return 0;
        k++;
    }
    return 1;
}

static int byAddress(const void* a, const void* b) {
    uint64_t x = *(const uint64_t*)a, y = *(const uint64_t*)b;
    return (x > y) - (x < y);
}

/* "state_functions": [address] of the functions a state's pointers may name; absent before them. */
static int loadStateFunctions(StateSchema* s, const JsonDoc* d, JsonRef list) {
    if (!isType(d, list, JSON_ARRAY)) return 1;
    int32_t n = jsonCount(d, list);
    s->stateFns = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)n * sizeof *s->stateFns + 1);
    if (!s->stateFns) return 0;
    for (JsonRef r = n ? jsonFirst(d, list) : JSON_NONE; r != JSON_NONE; r = jsonNext(d, r)) {
        if (jsonType(d, r) == JSON_INT) s->stateFns[s->stateFnCount++] = rebaseAddr(s, (uint64_t)jsonInt(d, r));
    }
    qsort(s->stateFns, (size_t)s->stateFnCount, sizeof *s->stateFns, byAddress);
    return 1;
}

/* "constants": [[lo, hi]] of the constant data a state's pointers may name; absent before them. */
static int loadConstants(StateSchema* s, const JsonDoc* d, JsonRef list) {
    if (!isType(d, list, JSON_ARRAY)) return 1;
    int32_t n = jsonCount(d, list);
    s->constants = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)n * sizeof *s->constants + 1);
    if (!s->constants) return 0;
    for (JsonRef r = n ? jsonFirst(d, list) : JSON_NONE; r != JSON_NONE; r = jsonNext(d, r)) {
        JsonRef lo = isType(d, r, JSON_ARRAY) ? jsonFirst(d, r) : JSON_NONE;
        JsonRef hi = lo != JSON_NONE ? jsonNext(d, lo) : JSON_NONE;
        if (!isType(d, lo, JSON_INT) || !isType(d, hi, JSON_INT)) continue;
        s->constants[s->constantCount][0] = rebaseAddr(s, (uint64_t)jsonInt(d, lo));
        s->constants[s->constantCount++][1] = rebaseAddr(s, (uint64_t)jsonInt(d, hi));
    }
    return 1;
}

static int spanRefused(const char* what, const char* name, uint64_t lo, uint64_t hi, char* err, size_t errSize) {
    if (hi >= lo && hi - lo <= (uint64_t)ST_MAX_EXTENT) return 0;
    if (err && errSize) snprintf(err, errSize, "%s %s does not end within 32 MiB of its start", what, name);
    return 1;
}

/* Whether every variable and range of addresses is of a size there can be: what an address in one is from its start
 * is then a number that can be added to and multiplied. 0 with err. */
static int spansFit(const StateSchema* s, char* err, size_t errSize) {
    if (s->badBias) {
        if (err && errSize) snprintf(err, errSize, "load bias moves an address to 0");
        return 0;
    }
    for (int32_t i = 0; i < s->varCount; i++) {
        const StVar* v = &s->vars[i];
        if (v->size < 0 || (uint64_t)v->size > (uint64_t)ST_MAX_EXTENT || (uint64_t)v->size > UINT64_MAX - v->addr) {
            if (err && errSize) snprintf(err, errSize, "variable %s does not end within 32 MiB of its start", v->name);
            return 0;
        }
    }
    for (int32_t i = 0; i < s->symbolCount; i++) {
        const StSymbol* y = &s->symbols[i];
        if ((y->kind == 'r' || y->kind == 'R') && y->size && !startsWith(y->name, ".L") &&
            !startsWith(y->name, "xgsrc_")) {
            if (y->size > (uint64_t)ST_MAX_EXTENT || y->size > UINT64_MAX - y->addr) {
                if (err && errSize) {
                    snprintf(err, errSize, "constant symbol %s does not end within 32 MiB of its start", y->name);
                }
                return 0;
            }
        }
    }
    for (int32_t i = 0; i < s->sectionCount; i++) {
        if (spanRefused("section", s->sections[i].name, s->sections[i].lo, s->sections[i].hi, err, errSize)) return 0;
    }
    for (int32_t i = 0; i < s->regionCount; i++) {
        if (spanRefused("region", s->regions[i].name, s->regions[i].lo, s->regions[i].hi, err, errSize)) return 0;
    }
    for (int32_t i = 0; i < s->roCount; i++) {
        if (spanRefused("read-only range", "", s->ro[i][0], s->ro[i][1], err, errSize)) return 0;
    }
    for (int32_t i = 0; i < s->constantCount; i++) {
        if (spanRefused("range of constants", "", s->constants[i][0], s->constants[i][1], err, errSize)) return 0;
    }
    return 1;
}

StateSchema* stateSchemaParseAt(const char* json, size_t n, uint64_t bias, char* err, size_t errSize) {
    return stateSchemaParseWriterAt(json, n, bias, NULL, err, errSize);
}

StateSchema* stateSchemaParseWriterAt(const char* json, size_t n, uint64_t bias, StateSchemaPublished published,
                                      char* err, size_t errSize) {
    JsonDoc* d = jsonParse(json, n, err, errSize);
    if (!d) {
        return NULL;
    }
    StateSchema* s = calloc(1, sizeof *s);
    JsonRef root = jsonRoot(d);
    int ok = s && jsonType(d, root) == JSON_OBJECT;
    int refused = ok && !listsFit(d, root, err, errSize); /* err already says why */
    ok = ok && !refused;
    if (ok) {
        s->bias = bias; /* before anything is indexed by address: the indexes are those of the rebased addresses */
        const char* v = stringOr(s, d, root, "version");
        s->version = v ? v : "";
        JsonRef portable = jsonGet(d, root, "portable");
        s->portable = jsonType(d, portable) != JSON_FALSE;
        const char* why = stringOr(s, d, root, "portable_why");
        s->portableWhy = why ? why : "";
        const char* exe = stringOr(s, d, root, "exe");
        s->exe = exe ? exe : "";
        const char* image = stringOr(s, d, jsonGet(d, root, "image"), "id");
        s->imageId = image ? image : "";
        JsonRef sigs = jsonGet(d, root, "signatures");
        s->signatures = isType(d, sigs, JSON_INT) ? jsonInt(d, sigs) : 0;
        ok = loadTypes(s, d, jsonGet(d, root, "types"), &refused, err, errSize) && loadTypeNames(s, d, jsonGet(d, root, "type_names")) &&
             loadVars(s, d, jsonGet(d, root, "variables")) && loadFuncs(s, d, jsonGet(d, root, "functions")) &&
             loadSymbols(s, d, jsonGet(d, root, "symbols")) &&
             loadRanges(s, d, jsonGet(d, root, "sections"), &s->sections, &s->sectionCount) &&
             loadRanges(s, d, jsonGet(d, root, "regions"), &s->regions, &s->regionCount) &&
             loadHeapTypes(s, d, jsonGet(d, root, "heap_types"), &refused, err, errSize) &&
             loadCounted(s, d, jsonGet(d, root, "counted")) &&
             loadUnions(s, d, jsonGet(d, root, "unions")) && loadRules(s, d, jsonGet(d, root, "rules")) &&
             loadSymbolSigs(s, d, jsonGet(d, root, "symbol_sigs")) &&
             loadStateFunctions(s, d, jsonGet(d, root, "state_functions")) &&
             loadConstants(s, d, jsonGet(d, root, "constants"));
    }
    if (ok) {
        int32_t cycle = typeCycle(s);
        if (cycle != ST_NONE) {
            ok = 0;
            refused = 1;
            if (err && errSize) {
                if (cycle >= 0) {
                    snprintf(err, errSize, "type %s contains itself by value, or types nested over %d deep",
                             s->types[cycle].tid, ST_MAX_NEST);
                } else {
                    snprintf(err, errSize, "out of memory");
                }
            }
        }
    }
    if (ok) {
        JsonRef ro = jsonGet(d, root, "ro");
        s->roCount = jsonCount(d, ro);
        int legacy = published && !s->constants && !strcmp(s->exe, "xenogears.exe") && s->roCount < ST_MAX_RO;
        s->ro = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)(s->roCount + legacy) * sizeof *s->ro + 1);
        ok = s->ro != NULL;
        int32_t i = 0;
        for (JsonRef r = jsonFirst(d, ro); ok && r != JSON_NONE; r = jsonNext(d, r), i++) {
            JsonRef lo = jsonFirst(d, r);
            JsonRef hi = jsonNext(d, lo);
            JsonRef offset = jsonNext(d, hi);
            if (!isType(d, r, JSON_ARRAY) || !isType(d, lo, JSON_INT) || !isType(d, hi, JSON_INT) ||
                !isType(d, offset, JSON_INT)) {
                ok = 0;
                refused = 1;
                if (err && errSize) snprintf(err, errSize, "invalid read-only (ro) record: expected at least three integers");
                break;
            }
            s->ro[i][0] = rebaseAddr(s, (uint64_t)jsonInt(d, lo));
            s->ro[i][1] = rebaseAddr(s, (uint64_t)jsonInt(d, hi));
            s->ro[i][2] = (uint64_t)jsonInt(d, offset);
            /* Some Windows releases before the constants list mapped the whole .rdata section
             * in one record (up to 37 MiB). The writer needs address membership and file offsets,
             * not one contiguous object. Split just that record, then check both spans as usual. */
            uint64_t start = s->ro[i][0], end = s->ro[i][1], file = s->ro[i][2];
            if (legacy && end > start && end - start > ST_MAX_EXTENT) {
                legacy = 0; /* At most one extra record and one registry lookup. */
                if (end - start > 2 * ST_MAX_EXTENT || file > UINT64_MAX - (end - start) || !published(json, n)) {
                    continue; /* spansFit refuses the original range. */
                }
                s->ro[i][1] = start + ST_MAX_EXTENT;
                i++;
                s->ro[i][0] = start + ST_MAX_EXTENT;
                s->ro[i][1] = end;
                s->ro[i][2] = file + ST_MAX_EXTENT;
                s->roCount++;
            }
        }
        if (ok && !spansFit(s, err, errSize)) {
            ok = 0;
            refused = 1;
        }
        JsonRef parts = jsonGet(d, root, "parts");
        s->partCount = jsonCount(d, parts);
        s->parts = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)s->partCount * sizeof *s->parts + 1);
        s->partFiles = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)s->partCount * sizeof *s->partFiles + 1);
        s->partMore = arenaAlloc(&s->arena, &s->arenaBytes, (size_t)s->partCount * sizeof *s->partMore + 1);
        ok = ok && s->parts && s->partFiles && s->partMore;
        JsonRef more = jsonGet(d, root, "part_more"); /* (absent in a schema from before it: no other files) */
        i = 0;
        for (JsonRef r = jsonFirst(d, parts); ok && r != JSON_NONE; r = jsonNext(d, r), i++) {
            s->parts[i].name = keepString(s, jsonKey(d, r));
            s->partFiles[i] = keepString(s, jsonString(d, r));
            JsonRef files = jsonType(d, more) == JSON_OBJECT && s->parts[i].name ?
                                jsonGet(d, more, s->parts[i].name) : JSON_NONE;
            int32_t n = jsonType(d, files) == JSON_ARRAY ? jsonCount(d, files) : 0;
            s->partMore[i] = arenaAlloc(&s->arena, &s->arenaBytes, ((size_t)n + 1) * sizeof **s->partMore);
            ok = s->parts[i].name && s->partFiles[i] && s->partMore[i];
            int32_t k = 0;
            for (JsonRef f = n ? jsonFirst(d, files) : JSON_NONE; ok && f != JSON_NONE; f = jsonNext(d, f)) {
                if (jsonType(d, f) != JSON_STRING) continue; /* (statecanon: strings only) */
                s->partMore[i][k] = keepString(s, jsonString(d, f));
                ok = s->partMore[i][k++] != NULL;
            }
            if (ok) s->partMore[i][k] = NULL;
        }
        if (!ok && !refused && err && errSize) snprintf(err, errSize, "out of memory");
    } else if (s && !refused && err && errSize) {
        snprintf(err, errSize, "not a state schema, or out of memory");
    }
    if (s && s->lost && !refused) {
        ok = 0;
        if (err && errSize) snprintf(err, errSize, "a name of over %d characters, or out of memory", ST_MAX_NAME - 1);
    }
    jsonFree(d);
    if (!ok) {
        stateSchemaFree(s);
        return NULL;
    }
    return s;
}

StateSchema* stateSchemaParse(const char* json, size_t n, char* err, size_t errSize) {
    return stateSchemaParseAt(json, n, 0, err, errSize);
}

#define PACKED_MAGIC "XGSCHEMA"
#define MAX_FILE (JSON_MAX_TEXT + (1 << 16)) /* a schema's text, or that packed (statePackBound) */

static FILE* openRegularRead(const char* path) {
#if !defined(_WIN32) && !defined(XG_STATE_FUZZ_IO)
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(fd);
        errno = EISDIR;
        return NULL;
    }
    int fl = fcntl(fd, F_GETFL);
    if (fl >= 0) fcntl(fd, F_SETFL, fl & ~O_NONBLOCK);
    FILE* f = fdopen(fd, "rb");
    if (!f) {
        int e = errno;
        close(fd);
        errno = e;
    }
    return f;
#else
    return fopen(path, "rb");
#endif
}

StateSchema* stateSchemaLoadAt(const char* path, uint64_t bias, char* err, size_t errSize) {
    FILE* f = openRegularRead(path);
    if (!f) {
        if (err && errSize) snprintf(err, errSize, "cannot open %s", path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char* data = size > 0 && (size_t)size <= MAX_FILE ? malloc((size_t)size) : NULL;
    if (!data || fread(data, 1, (size_t)size, f) != (size_t)size) {
        fclose(f);
        free(data);
        if (err && errSize) snprintf(err, errSize, "cannot read %s", path);
        return NULL;
    }
    fclose(f);
    StateSchema* s = NULL;
    if ((size_t)size >= 16 && memcmp(data, PACKED_MAGIC, 8) == 0) {
        uint64_t raw;
        memcpy(&raw, data + 8, 8);
        char* text = raw <= JSON_MAX_TEXT && raw / STATE_PACK_RATIO <= (uint64_t)((size_t)size - 16)
                         ? malloc((size_t)raw + 1)
                         : NULL;
        if (text && stateUnpack((const uint8_t*)data + 16, (size_t)size - 16, (uint8_t*)text, (size_t)raw)) {
            s = stateSchemaParseAt(text, (size_t)raw, bias, err, errSize);
        } else if (err && errSize) {
            snprintf(err, errSize, "damaged packed schema %s", path);
        }
        free(text);
    } else {
        s = stateSchemaParseAt(data, (size_t)size, bias, err, errSize);
    }
    free(data);
    return s;
}

StateSchema* stateSchemaLoad(const char* path, char* err, size_t errSize) {
    return stateSchemaLoadAt(path, 0, err, errSize);
}

void stateSchemaFree(StateSchema* s) {
    if (!s) return;
    Map* maps[] = {&s->typeByTid, &s->typeNames, &s->varById, &s->varByName, &s->varPlatform, &s->funcByAddr,
                   &s->funcById, &s->retailByName, &s->symAddr, &s->textByAddr, &s->heapByHash, &s->countedByType,
                   &s->countedByName, &s->unionByType, &s->unionByName, &s->fnByRetail, &s->symbolSigByName};
    for (size_t i = 0; i < sizeof maps / sizeof maps[0]; i++) {
        mapFree(maps[i]);
    }
    while (s->arena) {
        Chunk* next = s->arena->next;
        free(s->arena);
        s->arena = next;
    }
    free(s);
}

/* ---- queries ------------------------------------------------------------------------------------ */

const char* stateSchemaVersion(const StateSchema* s) { return s->version; }
int stateSchemaPortable(const StateSchema* s, const char** why) {
    if (why) *why = s->portableWhy;
    return s->portable;
}
uint64_t stateSchemaBias(const StateSchema* s) { return s->bias; }
const char* stateSchemaImageId(const StateSchema* s) { return s->imageId; }
int32_t stateSchemaTypeCount(const StateSchema* s) { return s->typeCount; }
const StType* stateSchemaTypeAt(const StateSchema* s, int32_t i) {
    return i >= 0 && i < s->typeCount ? &s->types[i] : NULL;
}
int32_t stateSchemaType(const StateSchema* s, const char* tid) { return getName(&s->typeByTid, tid); }
int32_t stateSchemaTypeNamed(const StateSchema* s, const char* name) { return getName(&s->typeNames, name); }
const char* stateSchemaTidName(const StateSchema* s, int32_t type) {
    return type >= 0 && type < s->typeCount ? s->tidName[type] : NULL;
}

int32_t stateSchemaVarCount(const StateSchema* s) { return s->varCount; }
const StVar* stateSchemaVarAt(const StateSchema* s, int32_t i) {
    return i >= 0 && i < s->varCount ? &s->vars[i] : NULL;
}
int32_t stateSchemaVarById(const StateSchema* s, const char* id) { return getName(&s->varById, id); }
int32_t stateSchemaVarNamed(const StateSchema* s, const char* name) { return getName(&s->varByName, name); }
int32_t stateSchemaPlatformVar(const StateSchema* s, const char* file, const char* name) {
    return getPair(&s->varPlatform, file, name);
}

/* statecanon Schema.var_at: the spans are the variables' (address, address + max(size, 1)) */
int32_t stateSchemaVarHolding(const StateSchema* s, uint64_t addr) {
    int32_t lo = 0, hi = s->varCount; /* bisect_right on the addresses */
    while (lo < hi) {
        int32_t mid = (lo + hi) / 2;
        if (s->vars[mid].addr <= addr) lo = mid + 1;
        else hi = mid;
    }
    /* Every variable before lo starts at or below addr. */
    for (int32_t i = lo - 1; i >= 0;) {
        uint64_t distance = addr - s->vars[i].addr;
        if (distance < varSpan(&s->vars[i])) {
            return i;
        }
        if (i > 0 && s->varReach[i - 1] < addr) { /* none before it reaches as far */
            break;
        }
        if (i < s->varCount - 1 && distance > (UINT64_C(1) << 24)) {
            break;
        }
        i--;
        if (i >= 0 && addr - s->vars[i].addr > (UINT64_C(1) << 22)) {
            break;
        }
    }
    return ST_NONE;
}

int32_t stateSchemaScratchCount(const StateSchema* s) { return s->scratchCount; }
StRange stateSchemaScratch(const StateSchema* s, int32_t i) { return s->scratch[i]; }

static int typeHasScratch(const StateSchema* s, int32_t tid, int depth) {
    if (depth > ST_MAX_NEST || tid < 0 || tid >= s->typeCount) return 0;
    const StType* t = &s->types[tid];
    if (t->kind == ST_SCRATCH) return 1;
    if (t->kind == ST_ARR) return t->n > 0 && typeHasScratch(s, t->of, depth + 1);
    if (t->kind == ST_STRUCT || t->kind == ST_UNION) {
        for (int32_t i = 0; i < t->fieldCount; i++) {
            if (typeHasScratch(s, t->fields[i].type, depth + 1)) return 1;
        }
    }
    return 0;
}

static void zeroRange(uint64_t lo, uint64_t len, uint64_t secLo, uint64_t limit, uint8_t* buf) {
    if (len == 0) return;
    uint64_t hi = len <= UINT64_MAX - lo ? lo + len : UINT64_MAX;
    if (hi <= secLo || lo >= limit) return;
    uint64_t a = lo > secLo ? lo : secLo;
    uint64_t b = hi < limit ? hi : limit;
    if (b > a) memset(buf + (a - secLo), 0, (size_t)(b - a));
}

static void scrubType(const StateSchema* s, int32_t tid, uint64_t base, uint64_t secLo, uint64_t limit, uint8_t* buf,
                      int depth) {
    if (depth > ST_MAX_NEST || tid < 0 || tid >= s->typeCount) return;
    const StType* t = &s->types[tid];
    if (t->kind == ST_SCRATCH) {
        if (t->size > 0) zeroRange(base, (uint64_t)t->size, secLo, limit, buf);
        return;
    }
    if (t->kind == ST_ARR) {
        if (t->n <= 0 || t->of < 0 || t->of >= s->typeCount) return;
        const StType* el = &s->types[t->of];
        if (el->size <= 0) return;
        uint64_t es = (uint64_t)el->size;
        if (el->kind == ST_SCRATCH) {
            uint64_t total = (uint64_t)t->n <= UINT64_MAX / es ? (uint64_t)t->n * es : UINT64_MAX;
            zeroRange(base, total, secLo, limit, buf);
            return;
        }
        if (!typeHasScratch(s, t->of, depth + 1)) return;
        for (int64_t i = 0; i < t->n; i++) {
            uint64_t off = (uint64_t)i <= UINT64_MAX / es ? (uint64_t)i * es : UINT64_MAX;
            if (off > UINT64_MAX - base) break;
            uint64_t ea = base + off;
            if (ea >= limit) break;
            scrubType(s, t->of, ea, secLo, limit, buf, depth + 1);
        }
        return;
    }
    if (t->kind == ST_STRUCT || t->kind == ST_UNION) {
        for (int32_t j = 0; j < t->fieldCount; j++) {
            const StField* f = &t->fields[j];
            if (f->off < 0 || (uint64_t)f->off > UINT64_MAX - base) continue;
            scrubType(s, f->type, base + (uint64_t)f->off, secLo, limit, buf, depth + 1);
        }
    }
}

void stateSchemaScrubBuffer(const StateSchema* s, uint64_t secLo, uint64_t secHi, uint8_t* buf, size_t bufLen) {
    if (s == NULL || buf == NULL || bufLen == 0 || secHi <= secLo) return;
    uint64_t bufEnd = (uint64_t)bufLen <= UINT64_MAX - secLo ? secLo + (uint64_t)bufLen : UINT64_MAX;
    uint64_t limit = secHi < bufEnd ? secHi : bufEnd;
    for (int32_t i = 0; i < s->varCount; i++) {
        const StVar* v = &s->vars[i];
        if (v->addr >= limit) break;
        if (v->size <= 0) continue;
        uint64_t vEnd = (uint64_t)v->size <= UINT64_MAX - v->addr ? v->addr + (uint64_t)v->size : UINT64_MAX;
        if (vEnd <= secLo) continue;
        if (typeHasScratch(s, v->type, 0)) {
            scrubType(s, v->type, v->addr, secLo, limit, buf, 0);
        }
    }
    for (int32_t i = 0; i < s->scratchCount; i++) {
        StRange r = s->scratch[i];
        if (r.hi > r.lo) zeroRange(r.lo, r.hi - r.lo, secLo, limit, buf);
    }
}

int32_t stateSchemaFuncCount(const StateSchema* s) { return s->funcCount; }
const StFunc* stateSchemaFuncAt(const StateSchema* s, int32_t i) {
    return i >= 0 && i < s->funcCount ? &s->funcs[i] : NULL;
}

const StFunc* stateSchemaFuncAtAddress(const StateSchema* s, uint64_t addr) {
    int32_t f = mapGet(&s->funcByAddr, addr, NULL);
    return f >= 0 && f < s->funcCount ? &s->funcs[f] : NULL;
}

int stateSchemaFnIdentity(const StateSchema* s, uint64_t addr, char* out, size_t size) {
    int32_t f = mapGet(&s->funcByAddr, addr, NULL);
    if (f != ST_NONE) {
        snprintf(out, size, "%s", s->funcs[f].id);
        return 1;
    }
    int32_t t = mapGet(&s->textByAddr, addr, NULL);
    if (t != ST_NONE && s->text[t].nameCount) {
        const char* name = s->textNames[s->text[t].names];
        funcIdentity(name, retailOfName(s, name), out, size);
        return 1;
    }
    return 0;
}

int stateSchemaFnFind(const StateSchema* s, const char* identity, uint64_t* addr) {
    int32_t i = getName(&s->funcById, identity);
    if (i != ST_NONE) {
        *addr = s->funcIdAddr[i];
        return 1;
    }
    const char* name = strrchr(identity, ':'); /* ident.rsplit(":", 1)[-1] */
    name = name ? name + 1 : identity;
    char buf[512];
    snprintf(buf, sizeof buf, "fn:%s", name);
    i = getName(&s->funcById, buf);
    if (i != ST_NONE) {
        *addr = s->funcIdAddr[i];
        return 1;
    }
    if (stateSchemaSymbolFind(s, name, addr)) return 1;
    /* a game function renamed: "fn:<8 hex digits>:...", its retail address where one function has it */
    if (strncmp(identity, "fn:", 3) != 0 || strlen(identity) < 12 || identity[11] != ':') return 0;
    uint64_t retail = 0;
    for (int k = 3; k < 11; k++) {
        char ch = identity[k];
        int v = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : -1;
        if (v < 0) return 0;
        retail = retail * 16 + (uint64_t)v;
    }
    int32_t f = mapGet(&s->fnByRetail, retail, NULL);
    if (f < 0) return 0;
    *addr = s->funcs[f].addr;
    return 1;
}

uint64_t stateSchemaFnAddress(const StateSchema* s, const char* identity) {
    uint64_t a = 0;
    return stateSchemaFnFind(s, identity, &a) ? a : 0;
}

int32_t stateSchemaSymbolCount(const StateSchema* s) { return s->symbolCount; }
const StSymbol* stateSchemaSymbolAt(const StateSchema* s, int32_t i) {
    return i >= 0 && i < s->symbolCount ? &s->symbols[i] : NULL;
}

uint64_t stateSchemaSymbolAddress(const StateSchema* s, const char* name) {
    int32_t i = getName(&s->symAddr, name);
    return i == ST_NONE ? 0 : s->symbols[i].addr;
}

int stateSchemaSymbolFind(const StateSchema* s, const char* name, uint64_t* addr) {
    const StSymbol* y = stateSchemaSymbolNamed(s, name);
    if (!y) {
        return 0;
    }
    *addr = y->addr;
    return 1;
}

const StSymbol* stateSchemaSymbolNamed(const StateSchema* s, const char* name) {
    int32_t i = getName(&s->symAddr, name);
    return i == ST_NONE ? NULL : &s->symbols[i];
}

const char* stateSchemaExe(const StateSchema* s) { return s->exe; }

const char* stateSchemaSymbolBelow(const StateSchema* s, uint64_t addr, uint64_t* at) {
    int32_t lo = 0, hi = s->byAddrCount;
    while (lo < hi) {
        int32_t mid = (lo + hi) / 2;
        if (s->byAddr[mid]->addr <= addr) lo = mid + 1;
        else hi = mid;
    }
    if (lo == 0) {
        return NULL;
    }
    if (at) *at = s->byAddr[lo - 1]->addr;
    return s->byAddr[lo - 1]->name;
}

const StRange* stateSchemaNamedConstant(const StateSchema* s, uint64_t addr) {
    int32_t lo = 0, hi = s->roNamedCount;
    while (lo < hi) {
        int32_t mid = (lo + hi) / 2;
        if (s->roNamed[mid].lo <= addr) lo = mid + 1;
        else hi = mid;
    }
    if (lo > 0 && s->roNamed[lo - 1].lo <= addr && addr < s->roNamed[lo - 1].hi) {
        return &s->roNamed[lo - 1];
    }
    return NULL;
}

int stateSchemaReadOnly(const StateSchema* s, uint64_t addr, uint64_t* fileOffset) {
    for (int32_t i = 0; i < s->roCount; i++) {
        if (s->ro[i][0] <= addr && addr < s->ro[i][1]) {
            if (fileOffset) *fileOffset = s->ro[i][2] + (addr - s->ro[i][0]);
            return 1;
        }
    }
    return 0;
}

int32_t stateSchemaReadOnlyCount(const StateSchema* s) { return s->roCount; }

void stateSchemaReadOnlyAt(const StateSchema* s, int32_t i, uint64_t* lo, uint64_t* hi, uint64_t* fileOffset) {
    *lo = s->ro[i][0];
    *hi = s->ro[i][1];
    *fileOffset = s->ro[i][2];
}

int stateSchemaConstant(const StateSchema* s, uint64_t addr) {
    for (int32_t i = 0; i < s->constantCount; i++) {
        if (s->constants[i][0] <= addr && addr < s->constants[i][1]) return 1;
    }
    return !s->constants && stateSchemaReadOnly(s, addr, NULL);
}

int32_t stateSchemaConstantCount(const StateSchema* s) { return s->constants ? s->constantCount : s->roCount; }

void stateSchemaConstantAt(const StateSchema* s, int32_t i, uint64_t* lo, uint64_t* hi) {
    *lo = s->constants ? s->constants[i][0] : s->ro[i][0];
    *hi = s->constants ? s->constants[i][1] : s->ro[i][1];
}

static StRange findRange(const StRange* r, int32_t n, const char* name) {
    for (int32_t i = 0; i < n; i++) {
        if (strcmp(r[i].name, name) == 0) {
            return r[i];
        }
    }
    StRange none = {NULL, 0, 0};
    return none;
}

StRange stateSchemaSection(const StateSchema* s, const char* name) { return findRange(s->sections, s->sectionCount, name); }
int32_t stateSchemaSectionCount(const StateSchema* s) { return s->sectionCount; }
StRange stateSchemaSectionAt(const StateSchema* s, int32_t i) { return s->sections[i]; }
StRange stateSchemaRegion(const StateSchema* s, const char* name) { return findRange(s->regions, s->regionCount, name); }

const char* stateSchemaPartFile(const StateSchema* s, const char* part) { return stateSchemaPartFileAt(s, part, 0); }

const char* stateSchemaPartFileAt(const StateSchema* s, const char* part, int32_t k) {
    for (int32_t i = 0; i < s->partCount; i++) {
        if (strcmp(s->parts[i].name, part) == 0) {
            if (k == 0) return s->partFiles[i];
            for (int32_t j = 0; k > 0 && s->partMore[i][j]; j++) {
                if (--k == 0) return s->partMore[i][j];
            }
            return NULL;
        }
    }
    return NULL;
}

const StHeapType* stateSchemaHeapType(const StateSchema* s, uint32_t hash) {
    int32_t i = mapGet(&s->heapByHash, hash, NULL);
    return i == ST_NONE ? NULL : &s->heapTypes[i];
}
int32_t stateSchemaHeapTypeCount(const StateSchema* s) { return s->heapTypeCount; }

const StCounted* stateSchemaCounted(const StateSchema* s, int32_t type) {
    if (type < 0 || type >= s->typeCount) return NULL;
    int32_t i = getName(&s->countedByType, s->types[type].tid);
    return i == ST_NONE ? NULL : &s->counted[i];
}
const StCounted* stateSchemaCountedNamed(const StateSchema* s, const char* name) {
    int32_t i = getName(&s->countedByName, name);
    return i == ST_NONE ? NULL : &s->counted[i];
}
const StUnion* stateSchemaUnion(const StateSchema* s, int32_t type) {
    if (type < 0 || type >= s->typeCount) return NULL;
    int32_t i = getName(&s->unionByType, s->types[type].tid);
    return i == ST_NONE ? NULL : &s->unions[i];
}
const StUnion* stateSchemaUnionNamed(const StateSchema* s, const char* name) {
    int32_t i = getName(&s->unionByName, name);
    return i == ST_NONE ? NULL : &s->unions[i];
}

int64_t stateSchemaRulesLanguage(const StateSchema* s) { return s->rulesLanguage; }
int64_t stateSchemaSignatures(const StateSchema* s) { return s->signatures; }

int stateSchemaStateFunction(const StateSchema* s, uint64_t addr) {
    return !s->stateFns || bsearch(&addr, s->stateFns, (size_t)s->stateFnCount, sizeof addr, byAddress) != NULL;
}

/* ---- signatures (statecanon sig_type_end, sig_parts, sig_class, sig_fits; tools/state_schema.py fn_sig) ---- */

enum { SIG_MAX_PARAMS = 128, SIG_MAX_DEPTH = 64 };

typedef struct {
    size_t retEnd;                  /* the return type: sig[start, retEnd) */
    int params;                     /* how many, -1: no prototype ("(?)") */
    size_t at[SIG_MAX_PARAMS][2];   /* each parameter's type: sig[at[k][0], at[k][1]) */
} SigParts;

static long sigParts(const char* sig, size_t n, size_t i, SigParts* out, int depth);

static long sigTypeEnd(const char* sig, size_t n, size_t i, int depth) {
    if (i >= n || depth > SIG_MAX_DEPTH) return -1;
    char c = sig[i];
    if (c == 'v' || c == 'x') return (long)i + 1;
    if (c == 'i' || c == 'u' || c == 'f' || c == 'b' || c == 'c' || c == 'a') {
        size_t j = i + 1;
        while (j < n && sig[j] >= '0' && sig[j] <= '9') j++;
        if (c == 'a') return sigTypeEnd(sig, n, j, depth + 1);
        return j > i + 1 ? (long)j : -1;
    }
    if (c == 'p') return sigTypeEnd(sig, n, i + 1, depth + 1);
    if ((c == 's' || c == 'n') && i + 1 < n && sig[i + 1] == ':') {
        const char* e = memchr(sig + i + 2, ';', n - (i + 2));
        return e ? (long)(e - sig) + 1 : -1;
    }
    if (c == 'F') return sigParts(sig, n, i + 1, NULL, depth + 1);
    return -1;
}

/* The signature at sig[i]: where it ends, -1 when it is not one; its parts in out (NULL: only where it ends). */
static long sigParts(const char* sig, size_t n, size_t i, SigParts* out, int depth) {
    long j = sigTypeEnd(sig, n, i, depth);
    if (j < 0 || (size_t)j >= n || sig[j] != '(') return -1;
    if (out) {
        out->retEnd = (size_t)j;
        out->params = 0;
    }
    size_t k = (size_t)j + 1;
    if (k + 1 < n && sig[k] == '?' && sig[k + 1] == ')') {
        if (out) out->params = -1;
        return (long)k + 2;
    }
    if (k < n && sig[k] == ')') return (long)k + 1;
    for (int count = 0;; count++) {
        long e = k + 2 < n && memcmp(sig + k, "...", 3) == 0 ? (long)k + 3 : sigTypeEnd(sig, n, k, depth);
        if (e < 0 || count >= SIG_MAX_PARAMS) return -1;
        if (out) {
            out->at[count][0] = k;
            out->at[count][1] = (size_t)e;
            out->params = count + 1;
        }
        if ((size_t)e < n && sig[e] == ',') {
            k = (size_t)e + 1;
        } else if ((size_t)e < n && sig[e] == ')') {
            return e + 1;
        } else {
            return -1;
        }
    }
}

/* sig_class: how a value of type t (n bytes) travels in a call: "i" (an integer register), "p" (an address),
 * "f" (a float register), else the type itself. */
static const char* sigClass(const char* t, size_t n, size_t* len) {
    *len = 1;
    if (n && (t[0] == 'i' || t[0] == 'u' || t[0] == 'b')) return "i";
    if (n && t[0] == 'p') return "p";
    if (n == 2 && (memcmp(t, "f4", 2) == 0 || memcmp(t, "f8", 2) == 0)) return "f";
    *len = n;
    return t;
}

static int sigSameClass(const char* a, size_t an, const char* b, size_t bn) {
    size_t x, y;
    const char* ca = sigClass(a, an, &x);
    const char* cb = sigClass(b, bn, &y);
    return x == y && memcmp(ca, cb, x) == 0;
}

int stateSchemaSigFits(const char* want, const char* have) {
    if (!want || !have) return 0;
    if (strcmp(want, have) == 0) return 1;
    size_t wn = strlen(want), hn = strlen(have);
    SigParts w, h;
    if (sigParts(want, wn, 0, &w, 0) != (long)wn || sigParts(have, hn, 0, &h, 0) != (long)hn) return 0;
    /* the return: one of the kind its caller reads, or, where the pointer's type returns void, one in a register
     * the caller can leave unread (an integer, an address, a float or double) */
    if (!sigSameClass(want, w.retEnd, have, h.retEnd)) {
        size_t len;
        const char* hc = sigClass(have, h.retEnd, &len);
        if (!(w.retEnd == 1 && want[0] == 'v') || len != 1 || (hc[0] != 'i' && hc[0] != 'p' && hc[0] != 'f')) return 0;
    }
    if (w.params < 0 || h.params < 0) return 1;
    if (h.params > w.params) return 0;
    for (int k = 0; k < h.params; k++) {
        if (!sigSameClass(have + h.at[k][0], h.at[k][1] - h.at[k][0], want + w.at[k][0], w.at[k][1] - w.at[k][0])) {
            return 0;
        }
    }
    return 1;
}

const char* stateSchemaSymbolSig(const StateSchema* s, const char* name) {
    int32_t i = getName(&s->symbolSigByName, name);
    return i == ST_NONE ? NULL : s->symbolSigs[i];
}

int stateSchemaSigFitsAt(const StateSchema* s, uint64_t addr, const char* want) {
    const StFunc* f = stateSchemaFuncAtAddress(s, addr);
    if (f) return stateSchemaSigFits(want, f->sig);
    int32_t t = mapGet(&s->textByAddr, addr, NULL);
    for (int32_t k = 0; t != ST_NONE && k < s->text[t].nameCount; k++) {
        int32_t i = getName(&s->symbolSigByName, s->textNames[s->text[t].names + k]);
        if (i != ST_NONE && stateSchemaSigFits(want, s->symbolSigs[i])) return 1;
    }
    return 0;
}
int64_t stateSchemaRevision(const StateSchema* s) { return s->revision; }
int32_t stateSchemaRuleCount(const StateSchema* s) { return s->ruleCount; }
const StRule* stateSchemaRuleAt(const StateSchema* s, int32_t i) {
    return i >= 0 && i < s->ruleCount ? &s->rules[i] : NULL;
}
