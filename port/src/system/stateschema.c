/*
 * The state schema in C (stateschema.h). Each index is built as
 * tools/statecanon.py's Schema builds it, with the same orders and the same
 * first-or-last rules where two entries meet, so the C converter and the
 * reference decide alike.
 */

#include "stateschema.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "json.h"
#include "statecodec.h"

/* ---- an arena for the strings and arrays -------------------------------------------------------- */

typedef struct Chunk {
    struct Chunk* next;
    size_t used, size;
    char data[];
} Chunk;

static void* arenaAlloc(Chunk** arena, size_t n) {
    n = (n + 15) & ~(size_t)15;
    Chunk* c = *arena;
    if (!c || c->used + n > c->size) {
        size_t size = n > (1u << 20) ? n : (1u << 20);
        Chunk* fresh = malloc(sizeof *fresh + size);
        if (!fresh) {
            return NULL;
        }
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

static const char* arenaString(Chunk** arena, const char* s) {
    size_t n = strlen(s) + 1;
    char* p = arenaAlloc(arena, n);
    if (p) {
        memcpy(p, s, n);
    }
    return p;
}

/* ---- maps: strings or integers to an index ------------------------------------------------------ */

typedef struct {
    uint64_t* keys;     /* integer keys (or a string's hash) */
    const char** names; /* string keys, NULL for an integer map */
    int32_t* values;
    uint32_t cap;       /* a power of two; 0 empty */
    uint32_t used;
} Map;

static uint64_t hashString(const char* s) {
    uint64_t h = 1469598103934665603ull;
    for (; *s; s++) {
        h = (h ^ (uint8_t)*s) * 1099511628211ull;
    }
    return h;
}

static uint64_t mix(uint64_t k) {
    k ^= k >> 33;
    k *= 0xff51afd7ed558ccdull;
    k ^= k >> 33;
    return k;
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
        uint32_t j = (uint32_t)mix(m->keys[i]) & (cap - 1);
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
    uint32_t j = (uint32_t)mix(key) & (m->cap - 1);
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
    return mapPut(m, hashString(name), name, value, overwrite);
}

static int32_t getName(const Map* m, const char* name) {
    return mapGet(m, hashString(name), name);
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
    uint64_t bias;    /* added to every address the JSON gives (stateSchemaParseAt) */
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

static const char* stringOr(Chunk** arena, const JsonDoc* d, JsonRef obj, const char* key) {
    JsonRef r = jsonGet(d, obj, key);
    return jsonType(d, r) == JSON_STRING ? arenaString(arena, jsonString(d, r)) : NULL;
}

static int32_t typeRef(const StateSchema* s, const JsonDoc* d, JsonRef obj, const char* key) {
    JsonRef r = jsonGet(d, obj, key);
    return jsonType(d, r) == JSON_STRING ? getName(&s->typeByTid, jsonString(d, r)) : ST_NONE;
}

/* The largest type size, array count, field offset or bitfield start (in bits) a schema may give: 1 GiB, 64 times
 * the largest the generator writes today (tools/state_schema.py: 16 MiB sizes and counts), small enough that a size
 * times a count fits int64_t and a bit position fits int32_t. */
#define ST_MAX_EXTENT ((int64_t)1 << 30)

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
    s->types = arenaAlloc(&s->arena, (size_t)s->typeCount * sizeof *s->types + 1);
    if (!s->types) return 0;
    int32_t i = 0;
    for (JsonRef r = jsonFirst(d, types); r != JSON_NONE; r = jsonNext(d, r), i++) {
        s->types[i].tid = arenaString(&s->arena, jsonKey(d, r));
        if (!s->types[i].tid || !putName(&s->typeByTid, s->types[i].tid, i, 1)) return 0;
    }
    i = 0;
    for (JsonRef r = jsonFirst(d, types); r != JSON_NONE; r = jsonNext(d, r), i++) {
        StType* t = &s->types[i];
        JsonRef k = jsonGet(d, r, "k");
        t->kind = (uint8_t)kindOf(jsonString(d, k));
        const char* name = stringOr(&s->arena, d, r, "name");
        t->name = name ? name : "";
        t->size = rangedOr(d, r, "size", ST_MAX_EXTENT, t, NULL, bad, err, errSize);
        t->isSigned = jsonType(d, jsonGet(d, r, "signed")) == JSON_TRUE;
        t->fn = jsonType(d, jsonGet(d, r, "fn")) == JSON_TRUE;
        t->sig = stringOr(&s->arena, d, r, "sig");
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
            t->fields = arenaAlloc(&s->arena, (size_t)t->fieldCount * sizeof *t->fields + 1);
            if (!t->fields) return 0;
            int32_t j = 0;
            for (JsonRef f = jsonFirst(d, fields); f != JSON_NONE; f = jsonNext(d, f), j++) {
                StField* sf = &t->fields[j];
                const char* fname = stringOr(&s->arena, d, f, "name");
                sf->name = fname ? fname : "";
                sf->off = rangedOr(d, f, "off", ST_MAX_EXTENT, t, sf->name, bad, err, errSize);
                sf->type = typeRef(s, d, f, "type");
                sf->retail = intOr(d, f, "retail", ST_NO_RETAIL);
                sf->bits = (int32_t)rangedOr(d, f, "bits", 64, t, sf->name, bad, err, errSize);
                sf->bit = (int32_t)rangedOr(d, f, "bit", ST_MAX_EXTENT, t, sf->name, bad, err, errSize);
            }
        }
        if (*bad) return 0;
    }
    return 1;
}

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

/* A type that contains itself by value, by an explicit depth-first walk (a long legitimate chain does not reach
 * the C stack): its index, ST_NONE where there is none; -2 out of memory. A real C type cannot, but a damaged
 * schema could, and the converter's walks recurse through such a type without end. */
static int32_t typeCycle(const StateSchema* s) {
    if (s->typeCount <= 0) return ST_NONE;
    uint8_t* mark = calloc((size_t)s->typeCount, 1); /* 0 unvisited, 1 on the walk, 2 done */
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
                    mark[t] = 2;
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
    s->tidName = arenaAlloc(&s->arena, (size_t)s->typeCount * sizeof *s->tidName + 1);
    if (!s->tidName) return 0;
    NamedType* rows = malloc((size_t)(n ? n : 1) * sizeof *rows);
    if (!rows) return 0;
    int32_t m = 0;
    for (JsonRef r = jsonFirst(d, names); r != JSON_NONE; r = jsonNext(d, r)) {
        const char* name = arenaString(&s->arena, jsonKey(d, r));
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

/* The schema owns stored keys. With no arena, the caller frees the lookup key. */
static char* formatVarKey(Chunk** arena, const char* format, ...) {
    va_list args;
    va_start(args, format);
    int n = vsnprintf(NULL, 0, format, args);
    va_end(args);
    if (n < 0) return NULL;
    size_t size = (size_t)n + 1;
    char* key = arena ? arenaAlloc(arena, size) : malloc(size);
    if (!key) return NULL;
    va_start(args, format);
    int written = vsnprintf(key, size, format, args);
    va_end(args);
    if (written != n) {
        if (!arena) free(key);
        return NULL;
    }
    return key;
}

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
        v.name = stringOr(&s->arena, d, r, "name");
        v.addr = (uint64_t)intOr(d, r, "addr", 0) + s->bias;
        v.size = intOr(d, r, "size", 0);
        v.module = stringOr(&s->arena, d, r, "module");
        v.section = stringOr(&s->arena, d, r, "section");
        v.retail = intOr(d, r, "retail", ST_NO_RETAIL);
        v.platform = stringOr(&s->arena, d, r, "platform");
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
    s->vars = arenaAlloc(&s->arena, (size_t)m * sizeof *s->vars + 1);
    if (!s->vars) {
        free(all);
        return 0;
    }
    memcpy(s->vars, all, (size_t)m * sizeof *all);
    free(all);
    s->varCount = m;
    Map taken = {0};
    for (int32_t i = 0; i < m; i++) {
        StVar* v = &s->vars[i];
        if (v->module) {
            if (v->retail != ST_NO_RETAIL) {
                v->id = formatVarKey(&s->arena, "%s:%08llx", v->module, (unsigned long long)v->retail);
            } else {
                v->id = formatVarKey(&s->arena, "%s:pc:%s", v->module, v->name);
            }
        } else {
            v->id = formatVarKey(&s->arena, "pc:%s:%s", v->platform ? v->platform : "None", v->name);
        }
        if (v->id && getName(&taken, v->id) != ST_NONE) { /* an alias at one retail address */
            v->id = formatVarKey(&s->arena, "%s:%s", v->id, v->name);
        }
        if (!v->id || !putName(&taken, v->id, i, 1) || !putName(&s->varById, v->id, i, 1) ||
            !putName(&s->varByName, v->name, i, 0)) {
            mapFree(&taken);
            return 0;
        }
        if (v->platform) {
            const char* key = formatVarKey(&s->arena, "%s\n%s", v->platform, v->name);
            if (!key || !putName(&s->varPlatform, key, i, 1)) {
                mapFree(&taken);
                return 0;
            }
        }
    }
    mapFree(&taken);
    /* scratch64 variables (through arrays) */
    s->scratch = arenaAlloc(&s->arena, (size_t)m * sizeof *s->scratch + 1);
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
    const char* key = arenaString(&s->arena, id);
    if (!key) return 0;
    s->funcIdAddr[s->funcIdCount] = addr;
    if (!putName(&s->funcById, key, s->funcIdCount, 0)) return 0;
    s->funcIdCount++;
    return 1;
}

static int loadFuncs(StateSchema* s, const JsonDoc* d, JsonRef funcs) {
    int32_t n = jsonCount(d, funcs);
    s->funcs = arenaAlloc(&s->arena, (size_t)n * sizeof *s->funcs + 1);
    s->funcIdAddr = arenaAlloc(&s->arena, (size_t)n * 2 * sizeof *s->funcIdAddr + 1);
    if (!s->funcs || !s->funcIdAddr) return 0;
    char buf[512];
    int32_t i = 0;
    for (JsonRef r = jsonFirst(d, funcs); r != JSON_NONE; r = jsonNext(d, r), i++) {
        StFunc* f = &s->funcs[i];
        const char* name = stringOr(&s->arena, d, r, "name");
        f->name = name ? name : "";
        f->addr = (uint64_t)intOr(d, r, "addr", 0) + s->bias;
        f->retail = intOr(d, r, "retail", ST_NO_RETAIL);
        f->sig = stringOr(&s->arena, d, r, "sig");
        funcIdentity(f->name, f->retail, buf, sizeof buf);
        f->id = arenaString(&s->arena, buf);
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
    s->symbols = arenaAlloc(&s->arena, (size_t)n * sizeof *s->symbols + 1);
    s->byAddr = arenaAlloc(&s->arena, (size_t)n * sizeof *s->byAddr + 1);
    s->roNamed = arenaAlloc(&s->arena, (size_t)n * sizeof *s->roNamed + 1);
    s->text = arenaAlloc(&s->arena, (size_t)n * sizeof *s->text + 1);
    s->textNames = arenaAlloc(&s->arena, (size_t)n * sizeof *s->textNames + 1);
    if (!s->symbols || !s->byAddr || !s->roNamed || !s->text || !s->textNames) return 0;
    int32_t i = 0;
    for (JsonRef r = jsonFirst(d, syms); r != JSON_NONE; r = jsonNext(d, r), i++) {
        StSymbol* y = &s->symbols[i];
        JsonRef e = jsonFirst(d, r);
        y->name = arenaString(&s->arena, jsonString(d, e));
        e = jsonNext(d, e);
        y->addr = (uint64_t)jsonInt(d, e) + s->bias;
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
    *out = arenaAlloc(&s->arena, (size_t)n * sizeof **out + 1);
    if (!*out) return 0;
    int32_t i = 0;
    for (JsonRef r = jsonFirst(d, obj); r != JSON_NONE; r = jsonNext(d, r), i++) {
        JsonRef e = jsonFirst(d, r);
        (*out)[i].name = arenaString(&s->arena, jsonKey(d, r));
        (*out)[i].lo = (uint64_t)jsonInt(d, e) + s->bias;
        (*out)[i].hi = (uint64_t)jsonInt(d, jsonNext(d, e)) + s->bias;
        if (!(*out)[i].name) return 0;
    }
    *count = n;
    return 1;
}

static int loadHeapTypes(StateSchema* s, const JsonDoc* d, JsonRef obj, int* bad, char* err, size_t errSize) {
    int32_t n = jsonCount(d, obj);
    s->heapTypes = arenaAlloc(&s->arena, (size_t)n * sizeof *s->heapTypes + 1);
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
        h->name = stringOr(&s->arena, d, r, "name");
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
    s->counted = arenaAlloc(&s->arena, (size_t)n * sizeof *s->counted + 1);
    if (!s->counted) return 0;
    int32_t i = 0;
    for (JsonRef r = jsonFirst(d, obj); r != JSON_NONE; r = jsonNext(d, r), i++) {
        StCounted* c = &s->counted[i];
        c->type = getName(&s->typeByTid, jsonKey(d, r));
        c->name = stringOr(&s->arena, d, r, "name");
        c->array = stringOr(&s->arena, d, r, "array");
        c->count = stringOr(&s->arena, d, r, "count");
        c->extra = intOr(d, r, "extra", 0);
        const char* tid = arenaString(&s->arena, jsonKey(d, r));
        if (!c->name || !tid || !putName(&s->countedByType, tid, i, 1) ||
            !putName(&s->countedByName, c->name, i, 1)) {
            return 0;
        }
    }
    s->countedCount = n;
    return 1;
}

static int loadUnions(StateSchema* s, const JsonDoc* d, JsonRef obj) {
    int32_t n = jsonCount(d, obj);
    s->unions = arenaAlloc(&s->arena, (size_t)n * sizeof *s->unions + 1);
    if (!s->unions) return 0;
    int32_t i = 0;
    for (JsonRef r = jsonFirst(d, obj); r != JSON_NONE; r = jsonNext(d, r), i++) {
        StUnion* u = &s->unions[i];
        u->type = getName(&s->typeByTid, jsonKey(d, r));
        u->name = stringOr(&s->arena, d, r, "name");
        u->member = stringOr(&s->arena, d, r, "member");
        u->selector = stringOr(&s->arena, d, r, "selector");
        JsonRef views = jsonGet(d, r, "views");
        u->viewCount = jsonCount(d, views);
        u->views = arenaAlloc(&s->arena, (size_t)u->viewCount * sizeof *u->views + 1);
        if (!u->name || !u->views) return 0;
        int32_t j = 0;
        for (JsonRef v = jsonFirst(d, views); v != JSON_NONE; v = jsonNext(d, v), j++) {
            u->views[j] = arenaString(&s->arena, jsonString(d, v));
        }
        const char* tid = arenaString(&s->arena, jsonKey(d, r));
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
    *out = arenaAlloc(&s->arena, (size_t)*n * sizeof **out + 1);
    if (!*out) return -1;
    int32_t i = 0;
    for (JsonRef e = jsonFirst(d, r); e != JSON_NONE; e = jsonNext(d, e), i++) {
        (*out)[i] = arenaString(&s->arena, jsonString(d, e));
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
    out->at = stringOr(&s->arena, d, r, "at");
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
        out->name = arenaString(&s->arena, jsonString(d, target));
        if (!out->name) return 0;
    }
    if (out->on == ST_ON_FIELD || out->on == ST_ON_FIELDS) {
        int ok = stringList(s, d, jsonGet(d, r, "tids"), &out->tids, &out->tidCount);
        if (ok <= 0) return ok < 0 ? 0 : 1;
        out->types = arenaAlloc(&s->arena, (size_t)out->tidCount * sizeof *out->types + 1);
        if (!out->types) return 0;
        for (int32_t i = 0; i < out->tidCount; i++) out->types[i] = getName(&s->typeByTid, out->tids[i]);
    }
    if (out->kind == ST_RULE_WAS) {
        JsonRef old = jsonGet(d, r, "old");
        if (!isType(d, old, JSON_STRING)) return 1;
        out->old = arenaString(&s->arena, jsonString(d, old));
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
        out->map = arenaAlloc(&s->arena, (size_t)out->mapCount * sizeof *out->map + 1);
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
    s->rules = arenaAlloc(&s->arena, (size_t)n * sizeof *s->rules + 1);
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
    s->symbolSigs = arenaAlloc(&s->arena, (size_t)n * sizeof *s->symbolSigs + 1);
    if (!s->symbolSigs) return 0;
    int32_t k = 0;
    for (JsonRef r = n ? jsonFirst(d, obj) : JSON_NONE; r != JSON_NONE; r = jsonNext(d, r)) {
        if (jsonType(d, r) != JSON_STRING) continue; /* (statecanon sigs_at: a string, or none) */
        const char* name = arenaString(&s->arena, jsonKey(d, r));
        s->symbolSigs[k] = arenaString(&s->arena, jsonString(d, r));
        if (!name || !s->symbolSigs[k] || !putName(&s->symbolSigByName, name, k, 1)) return 0;
        k++;
    }
    return 1;
}

StateSchema* stateSchemaParseAt(const char* json, size_t n, uint64_t bias, char* err, size_t errSize) {
    JsonDoc* d = jsonParse(json, n, err, errSize);
    if (!d) {
        return NULL;
    }
    StateSchema* s = calloc(1, sizeof *s);
    JsonRef root = jsonRoot(d);
    int ok = s && jsonType(d, root) == JSON_OBJECT;
    int refused = 0; /* err already says why */
    if (ok) {
        s->bias = bias; /* before anything is indexed by address: the indexes are those of the rebased addresses */
        const char* v = stringOr(&s->arena, d, root, "version");
        s->version = v ? v : "";
        JsonRef portable = jsonGet(d, root, "portable");
        s->portable = jsonType(d, portable) != JSON_FALSE;
        const char* why = stringOr(&s->arena, d, root, "portable_why");
        s->portableWhy = why ? why : "";
        const char* exe = stringOr(&s->arena, d, root, "exe");
        s->exe = exe ? exe : "";
        const char* image = stringOr(&s->arena, d, jsonGet(d, root, "image"), "id");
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
             loadSymbolSigs(s, d, jsonGet(d, root, "symbol_sigs"));
    }
    if (ok) {
        int32_t cycle = typeCycle(s);
        if (cycle != ST_NONE) {
            ok = 0;
            refused = 1;
            if (err && errSize) {
                if (cycle >= 0) {
                    snprintf(err, errSize, "type %s contains itself by value", s->types[cycle].tid);
                } else {
                    snprintf(err, errSize, "out of memory");
                }
            }
        }
    }
    if (ok) {
        JsonRef ro = jsonGet(d, root, "ro");
        s->roCount = jsonCount(d, ro);
        s->ro = arenaAlloc(&s->arena, (size_t)s->roCount * sizeof *s->ro + 1);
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
            s->ro[i][0] = (uint64_t)jsonInt(d, lo) + s->bias;
            s->ro[i][1] = (uint64_t)jsonInt(d, hi) + s->bias;
            s->ro[i][2] = (uint64_t)jsonInt(d, offset);
        }
        JsonRef parts = jsonGet(d, root, "parts");
        s->partCount = jsonCount(d, parts);
        s->parts = arenaAlloc(&s->arena, (size_t)s->partCount * sizeof *s->parts + 1);
        s->partFiles = arenaAlloc(&s->arena, (size_t)s->partCount * sizeof *s->partFiles + 1);
        s->partMore = arenaAlloc(&s->arena, (size_t)s->partCount * sizeof *s->partMore + 1);
        ok = ok && s->parts && s->partFiles && s->partMore;
        JsonRef more = jsonGet(d, root, "part_more"); /* (absent in a schema from before it: no other files) */
        i = 0;
        for (JsonRef r = jsonFirst(d, parts); ok && r != JSON_NONE; r = jsonNext(d, r), i++) {
            s->parts[i].name = arenaString(&s->arena, jsonKey(d, r));
            s->partFiles[i] = arenaString(&s->arena, jsonString(d, r));
            JsonRef files = jsonType(d, more) == JSON_OBJECT && s->parts[i].name ?
                                jsonGet(d, more, s->parts[i].name) : JSON_NONE;
            int32_t n = jsonType(d, files) == JSON_ARRAY ? jsonCount(d, files) : 0;
            s->partMore[i] = arenaAlloc(&s->arena, ((size_t)n + 1) * sizeof **s->partMore);
            ok = s->partMore[i] != NULL;
            int32_t k = 0;
            for (JsonRef f = n ? jsonFirst(d, files) : JSON_NONE; ok && f != JSON_NONE; f = jsonNext(d, f)) {
                if (jsonType(d, f) != JSON_STRING) continue; /* (statecanon: strings only) */
                s->partMore[i][k] = arenaString(&s->arena, jsonString(d, f));
                ok = s->partMore[i][k++] != NULL;
            }
            if (ok) s->partMore[i][k] = NULL;
        }
        if (!ok && !refused && err && errSize) snprintf(err, errSize, "out of memory");
    } else if (s && !refused && err && errSize) {
        snprintf(err, errSize, "not a state schema, or out of memory");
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

StateSchema* stateSchemaLoadAt(const char* path, uint64_t bias, char* err, size_t errSize) {
    FILE* f = fopen(path, "rb");
    if (!f) {
        if (err && errSize) snprintf(err, errSize, "cannot open %s", path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char* data = size > 0 ? malloc((size_t)size) : NULL;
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
        char* text = raw < ((uint64_t)1 << 32) ? malloc((size_t)raw + 1) : NULL;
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
    char* key = formatVarKey(NULL, "%s\n%s", file, name);
    if (!key) return ST_NONE;
    int32_t i = getName(&s->varPlatform, key);
    free(key);
    return i;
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
        uint64_t span = s->vars[i].size > 1 ? s->vars[i].size : 1;
        if (distance < span) {
            return i;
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
    int32_t i = getName(&s->symAddr, name);
    if (i == ST_NONE) {
        return 0;
    }
    *addr = s->symbols[i].addr;
    return 1;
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
