/* The state converter (stateconvert.h): tools/statecanon.py convert in C.
 *
 *   stateconverttest       the checks, on two small layouts of one program
 *   stateconverttest convert A.xgs SCHEMA_A T.xgs SCHEMA_B OUT.xgs [--stackless] [--moment]
 *                          A's state as B's, the template T giving B's chunk order and host parts,
 *                          written as statecanon.py write_state writes one (T's header and thumbnail,
 *                          the body stored unpacked); the strings come from each schema's "exe".
 *                          --moment: T is B's state at another moment (stateConvertTemplate first, as a
 *                          slot's load does).
 *                          --trace-guard FILE: for tools/test_stateconvert_c.py, the decoded body
 *                          followed by the same bytes after guarding the copy independently. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#define close _close
#define dup _dup
#define dup2 _dup2
#define fdopen _fdopen
#define fileno _fileno
#else
#include <unistd.h>
#endif
#if defined(__unix__) || defined(__APPLE__)
#include <sys/resource.h>
#endif

#include "../statecodec.h"
#include "../stateconvert.h"
#include "../statefile.h"
#include "../stateschema.h"

static int failures;

static void check(int ok, const char* what) {
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

/* ---- bodies: chunks of tag, u32 size, bytes ------------------------------------------------------ */

typedef struct {
    uint8_t* p;
    size_t n, cap;
} Bytes;

static void bytesAdd(Bytes* b, const void* data, size_t n) {
    if (b->n + n > b->cap) {
        size_t cap = b->cap ? b->cap : 256;
        while (cap < b->n + n) cap *= 2;
        b->p = realloc(b->p, cap);
        b->cap = cap;
    }
    if (n) memcpy(b->p + b->n, data, n);
    b->n += n;
}

static void chunk(Bytes* b, const char* tag, const void* data, uint32_t n) {
    uint8_t tl = (uint8_t)strlen(tag);
    bytesAdd(b, &tl, 1);
    bytesAdd(b, tag, tl);
    uint8_t size[4] = {(uint8_t)n, (uint8_t)(n >> 8), (uint8_t)(n >> 16), (uint8_t)(n >> 24)};
    bytesAdd(b, size, 4);
    bytesAdd(b, data, n);
}

static void put64(uint8_t* p, uint64_t v) {
    for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static void put32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static uint64_t get64(const uint8_t* p);
static uint32_t get32(const uint8_t* p);

/* ---- two layouts of one small program ------------------------------------------------------------ */

#define SHIFT 0x1000000ull /* B is linked 16 MiB above A, as build/pc/schema2 is */
#define PAIR_HASH 0x1234abcdu
#define PTRS_HASH 0x1234abceu
#define SAMPLES_HASH 0x1234abcfu

/* The schema's "unions" object (none but in noMemberUnionChecks and selectedUnionChecks). */
static const char* schemaUnions = "{}";

/* The schema of layout A (shift 0) or B (shift SHIFT, layoutB). A has "gone", B "fresh" in its place.
 * Another shift moves every address by it (modulo 2^64): the same layout linked elsewhere. */
static char* schemaText(uint64_t shift, int layoutB) {
    static const char* const vars[][4] = {
        /* name, offset in main.data, type, retail */
        {"counter", "0", "20", "2147549184"},  {"ptr", "8", "30", "2147549192"},      {"pair", "16", "10", "2147549200"},
        {"fnptr", "32", "40", "2147549216"},   {"str", "40", "50", "2147549224"},     {"safePointId", "48", "20", "null"},
        {"heapFirstBlockData", "56", "80", "null"}, {"heapPtr", "64", "30", "2147549248"}, {"wild", "80", "30", "2147549264"},
    };
    char* out = malloc(16384);
    size_t n = 0;
    n += (size_t)snprintf(out + n, 16384 - n,
        "{\"version\": \"us\", \"exe\": \"\","
        " \"types\": {\"10\": {\"k\": \"struct\", \"size\": 16, \"name\": \"Pair\", \"owner\": \"game\", \"fields\": ["
        "    {\"name\": \"m0_a\", \"off\": 0, \"type\": \"20\", \"retail\": 0},"
        "    {\"name\": \"m8_p\", \"off\": 8, \"type\": \"30\", \"retail\": 4}]},"
        "  \"11\": {\"k\": \"struct\", \"size\": 8, \"name\": \"Samples\", \"owner\": \"port\", \"fields\": ["
        "    {\"name\": \"count\", \"off\": 0, \"type\": \"20\", \"retail\": null},"
        "    {\"name\": \"values\", \"off\": 4, \"type\": \"22\", \"retail\": null}]},"
        "  \"20\": {\"k\": \"int\", \"size\": 4, \"signed\": true, \"name\": \"s32\"},"
        "  \"21\": {\"k\": \"int\", \"size\": 2, \"signed\": true, \"name\": \"s16\"},"
        "  \"22\": {\"k\": \"arr\", \"of\": \"%s\", \"n\": 1, \"size\": %d},"
        "  \"30\": {\"k\": \"ptr\", \"size\": 8, \"fn\": false, \"to\": \"20\"},"
        "  \"40\": {\"k\": \"ptr\", \"size\": 8, \"fn\": true},"
        "  \"50\": {\"k\": \"ptr\", \"size\": 8, \"fn\": false, \"to\": \"60\"},"
        "  \"60\": {\"k\": \"int\", \"size\": 1, \"signed\": true, \"name\": \"char\"},"
        "  \"80\": {\"k\": \"ptr\", \"size\": 8, \"fn\": false},"
        "  \"35\": {\"k\": \"ptr\", \"size\": 8, \"fn\": false, \"to\": \"36\"},"
        "  \"36\": {\"k\": \"struct\", \"size\": 0, \"name\": \"HwEventArg\", \"owner\": \"port\", \"fields\": []},"
        "  \"70\": {\"k\": \"ptr\", \"size\": 8, \"fn\": false, \"to\": \"%s\"},"
        "  \"%s\": {\"k\": \"struct\", \"size\": 16, \"name\": \"struct <anon>\", \"owner\": \"port\", \"fields\": ["
        "    {\"name\": \"at\", \"off\": 0, \"type\": \"20\", \"retail\": null},"
        "    {\"name\": \"arg\", \"off\": 8, \"type\": \"30\", \"retail\": null}]}},"
        " \"type_names\": {\"Pair\": \"10\", \"Samples\": \"11\", \"s32\": \"20\"},"
        " \"variables\": [",
        layoutB ? "20" : "21", layoutB ? 4 : 2,
        /* hw.queue's element: an unnamed struct (MinGW's LTO drops its typedef), at another DWARF offset in B */
        layoutB ? "91" : "90", layoutB ? "91" : "90");
    for (size_t i = 0; i < sizeof vars / sizeof vars[0]; i++) {
        n += (size_t)snprintf(out + n, 16384 - n,
            "{\"name\": \"%s\", \"addr\": %llu, \"size\": %s, \"module\": \"main\", \"section\": \"data\", \"retail\": %s,"
            " \"platform\": null, \"tid\": \"%s\"}, ",
            vars[i][0], (unsigned long long)(0x1000 + shift + strtoull(vars[i][1], NULL, 10)),
            strcmp(vars[i][2], "10") == 0 ? "16" : strcmp(vars[i][2], "20") == 0 ? "4" : "8", vars[i][3], vars[i][2]);
    }
    n += (size_t)snprintf(out + n, 16384 - n,
        "{\"name\": \"%s\", \"addr\": %llu, \"size\": 4, \"module\": \"main\", \"section\": \"data\", \"retail\": %s,"
        " \"platform\": null, \"tid\": \"20\"},"
        "  {\"name\": \"konst\", \"addr\": %llu, \"size\": 4, \"module\": \"main\", \"section\": \"data\", \"retail\": null,"
        "   \"platform\": null, \"tid\": \"20\", \"const\": true},"
        "  {\"name\": \"thing\", \"addr\": %llu, \"size\": 4, \"module\": null, \"section\": null, \"retail\": null,"
        "   \"platform\": \"system/hw.c\", \"tid\": \"20\"},"
        "  {\"name\": \"queue\", \"addr\": %llu, \"size\": 8, \"module\": null, \"section\": null, \"retail\": null,"
        "   \"platform\": \"system/hw.c\", \"tid\": \"70\"}],"
        " \"functions\": [{\"name\": \"func_a\", \"addr\": %llu, \"side\": \"game\", \"retail\": 2147614720}],"
        " \"symbols\": [[\"func_a\", %llu, 16, \"T\"], [\"text_hello\", %llu, 0, \"r\"]],"
        " \"ro\": [[%llu, %llu, 0]],"
        " \"sections\": {\"main.data\": [%llu, %llu]},"
        " \"regions\": {\"heapArena\": [%llu, %llu], \"gameStack\": [%llu, %llu], \"pcScratchpad\": [%llu, %llu]},"
        " \"parts\": {\"hw\": \"system/hw.c\"},"
        " \"heap_types\": {\"%08x\": {\"name\": \"Pair\", \"spec\": {\"tid\": \"10\"}},"
        "                \"%08x\": {\"name\": \"uptr\", \"spec\": \"ptrs\"},"
        "                \"%08x\": {\"name\": \"Samples\", \"spec\": {\"tid\": \"11\"}}},"
        " \"counted\": {\"11\": {\"name\": \"Samples\", \"array\": \"values\", \"count\": \"count\"}}, \"unions\": %s}",
        layoutB ? "fresh" : "gone", (unsigned long long)(0x1048 + shift), layoutB ? "2147549296" : "2147549256",
        (unsigned long long)(0x1058 + shift), (unsigned long long)(0x1060 + shift),
        (unsigned long long)(0x5000 + shift), (unsigned long long)(0x400000 + shift), (unsigned long long)(0x400000 + shift),
        (unsigned long long)(0x2000 + shift), (unsigned long long)(0x2000 + shift), (unsigned long long)(0x2100 + shift),
        (unsigned long long)(0x1000 + shift), (unsigned long long)(0x1100 + shift), (unsigned long long)(0x10000 + shift),
        (unsigned long long)(0x10100 + shift), (unsigned long long)(0x20000 + shift), (unsigned long long)(0x21000 + shift),
        (unsigned long long)(0x30000 + shift), (unsigned long long)(0x30400 + shift), PAIR_HASH, PTRS_HASH, SAMPLES_HASH, schemaUnions);
    return out;
}

/* The second queue element's argument: a number there (hw.c's events keep one), 0 by default. */
static uint64_t queueNumber;

/* Layout A's state (template 0), or a template of layout B: the same chunks, B's own bytes in another
 * order (which the converter must ignore but for their order and sizes). */
static void stateBody(Bytes* b, int template, uint32_t safePoint) {
    uint8_t data[0x100] = {0}, heap[0x100] = {0};
    if (!template) {
        put32(data + 0, 0x11223344);                      /* counter */
        put64(data + 8, 0x1000);                          /* ptr: &counter */
        put32(data + 16, 0xFFFFFFFBu);                    /* pair.m0_a: -5 */
        put64(data + 24, 0x1010);                         /* pair.m8_p: &pair.m0_a */
        put64(data + 32, 0x400000);                       /* fnptr: func_a */
        put64(data + 40, 0x2000);                         /* str: "hello" */
        put32(data + 48, safePoint);                      /* safePointId */
        put64(data + 56, 0x10010);                        /* heapFirstBlockData */
        put64(data + 64, 0x10018);                        /* heapPtr: the heap Pair's m8_p */
        put64(data + 80, 0xDEAD0000);                     /* wild: nothing known */
        put32(data + 72, 0x99);                           /* gone */
        put32(data + 88, 0x77777777);                     /* konst: the writer's own constant, not carried */
        data[0x80] = 0x5A;                                /* outside every variable: not carried */
        put64(heap + 0, 0x10030);                         /* block 0: next */
        put32(heap + 8, (2u << 21) | 0x123);              /* owner 2, a caller */
        put32(heap + 12, PAIR_HASH);                      /* the type the allocation named: Pair */
        put32(heap + 16, 7);                              /* Pair.m0_a */
        put64(heap + 24, 0x1000);                         /* Pair.m8_p: &counter */
        put64(heap + 32, 0);                              /* the end: next */
        put32(heap + 40, (1u << 21) | 0x55);              /* the end marker */
    } else {
        memset(data, 0xEE, sizeof data);
        memset(heap, 0xEE, sizeof heap);
    }
    uint8_t sp[8] = {1, 2, 3, 4, 5, 6, 7, 8}, stack[16] = {9, 9, 9, 9}, thing[4] = {0x0D, 0x0C, 0x0B, 0x0A};
    uint8_t raw[5] = {'a', 'b', 'c', 'd', 'e'};
    uint8_t queue[32];
    memset(queue, 0xEE, sizeof queue);
    if (!template) { /* the array hw.c's queue points at: {at, arg} twice */
        memset(queue, 0, sizeof queue);
        put32(queue + 0, 3);
        put64(queue + 8, 0x1000); /* &counter */
        put32(queue + 16, 0xFFFFFFFFu);
        put64(queue + 24, queueNumber);
    }
    if (template) {
        chunk(b, "zz.raw", raw, 5);
        chunk(b, "mem.main.data", data, sizeof data);
        chunk(b, "mem.heap", heap, sizeof heap);
        chunk(b, "mem.stack.sp", sp, 8);
        chunk(b, "mem.stack", stack, 16);
        chunk(b, "hw.thing", raw, 4);
        chunk(b, "hw.queue", queue, sizeof queue);
    } else {
        chunk(b, "mem.main.data", data, sizeof data);
        chunk(b, "mem.heap", heap, sizeof heap);
        chunk(b, "mem.stack.sp", sp, 8);
        chunk(b, "mem.stack", stack, 16);
        chunk(b, "hw.thing", thing, 4);
        chunk(b, "hw.queue", queue, sizeof queue);
        chunk(b, "zz.raw", raw, 3);
    }
}

/* What statecanon makes of A's state in B's layout. */
static void expectedBody(Bytes* b, int stackless) {
    uint8_t data[0x100] = {0}, heap[0x100] = {0};
    put32(data + 0, 0x11223344);
    put64(data + 8, 0x1000 + SHIFT);
    put32(data + 16, 0xFFFFFFFBu);
    put64(data + 24, 0x1010 + SHIFT);
    put64(data + 32, 0x400000 + SHIFT);
    put64(data + 40, 0x2000 + SHIFT);
    put32(data + 48, 5);
    put64(data + 56, 0x10010 + SHIFT);
    put64(data + 64, 0x10018 + SHIFT); /* (an s32* at the heap Pair's m8_p: in an object, carried) */
    put64(data + 80, 0); /* wild: a number, which no conversion carries as a pointer (xg-89ft.6, unfit) */
    /* fresh at 72 left zero; outside every variable (the writer's 0x5A at 0x80 among them) and konst: the
     * reader's own bytes, as its template has them (a jump table follows its build's code) */
    memset(data + 4, 0xEE, 4);
    memset(data + 52, 0xEE, 4);
    memset(data + 76, 0xEE, 4);
    memset(data + 88, 0xEE, 0x100 - 88);
    put64(heap + 0, 0x10030 + SHIFT);
    put32(heap + 8, 2u << 21); /* the caller left zero */
    put32(heap + 12, PAIR_HASH);
    put32(heap + 16, 7);
    put64(heap + 24, 0x1000 + SHIFT);
    put32(heap + 40, 1u << 21);
    uint8_t raw[5] = {'a', 'b', 'c', 0, 0}, thing[4] = {0x0D, 0x0C, 0x0B, 0x0A}, zero[8] = {0};
    uint8_t sp[8] = {1, 2, 3, 4, 5, 6, 7, 8}, stack[16] = {9, 9, 9, 9}, queue[32] = {0};
    put32(queue + 0, 3);
    put64(queue + 8, 0x1000 + SHIFT); /* the element of B's own type: its pointer moved */
    put32(queue + 16, 0xFFFFFFFFu);
    put64(queue + 24, queueNumber);
    chunk(b, "zz.raw", raw, 5);
    chunk(b, "mem.main.data", data, sizeof data);
    chunk(b, "mem.heap", heap, sizeof heap);
    if (stackless) {
        chunk(b, "mem.stack.sp", zero, 8);
        chunk(b, "mem.stack", zero, 0);
    } else {
        chunk(b, "mem.stack.sp", sp, 8);
        chunk(b, "mem.stack", stack, 16);
    }
    chunk(b, "hw.thing", thing, 4);
    chunk(b, "hw.queue", queue, sizeof queue);
}

static int64_t warningCount(const StateConvertWarning* w, int32_t n, const char* text) {
    for (int32_t i = 0; i < n; i++) {
        if (strcmp(w[i].text, text) == 0) return w[i].count;
    }
    return 0;
}

/* Count address lookups and keep the one string these fixtures reach for conversion. */
typedef struct {
    StateStrings inner;
    int count;
    uint64_t addr;
    const uint8_t* text;
    size_t len;
} Asked;

static int askedAt(void* user, uint64_t addr, const uint8_t** text, size_t* len) {
    Asked* a = user;
    a->count++;
    a->addr = addr;
    if (!a->inner.at(a->inner.user, addr, text, len)) return 0;
    a->text = *text;
    a->len = *len;
    return 1;
}

static int askedFind(void* user, const uint8_t* text, size_t len, uint64_t* addr) {
    const Asked* a = user;
    return a->inner.find(a->inner.user, text, len, addr);
}

static int recordedAt(void* user, uint64_t addr, const uint8_t** text, size_t* len) {
    const Asked* a = user;
    if (!a->text || addr != a->addr) return 0;
    *text = a->text;
    *len = a->len;
    return 1;
}

static void stringChecks(void) {
    static const uint8_t first[] = "\0shared\0copy\0copy\0\0";
    uint8_t second[sizeof "shared" + 4097 + 1];
    memcpy(second, "shared", sizeof "shared");
    memset(second + sizeof "shared", 'x', 4097);
    second[sizeof second - 1] = 0;

    /* Put the higher address first so schema order differs from address order. */
    const StateRoSegment segments[] = {
        {0x4000, 0x4100, first, sizeof first - 1},
        {0x2000, 0x2000 + sizeof second, second, sizeof second},
    };
    StateRoStrings* ro = stateRoStringsNew(segments, 2);
    check(ro != NULL, "allocate read-only string lookup");
    if (!ro) return;

    StateStrings s = stateRoStrings(ro);
    const uint8_t* text;
    size_t len;
    uint64_t at;
    check(s.find(s.user, (const uint8_t*)"shared", sizeof "shared" - 1, &at) &&
              at == segments[0].lo + 1,
          "a string shared by two segments resolves to the first segment in schema order");
    check(s.find(s.user, (const uint8_t*)"copy", sizeof "copy" - 1, &at) &&
              at == segments[0].lo + sizeof "\0shared",
          "duplicate strings after NULs in one segment resolve to the first copy");
    check(!s.at(s.user, segments[0].lo + segments[0].size, &text, &len),
          "no string at the byte count of a short segment");
    check(!s.at(s.user, segments[1].lo + sizeof "shared", &text, &len),
          "no string when its NUL is beyond the 4096-byte window");
    check(!s.find(s.user, (const uint8_t*)"", 0, &at),
          "consecutive NULs do not index the empty string");
    stateRoStringsFree(ro);
}

/* B still has the text_hello symbol, but it now names another string of the same length. */
static void stringRelocationChecks(const StateSchema* sa, const StateSchema* sb, StateStrings writerStrings) {
    Bytes a = {0}, t = {0};
    uint8_t data[0x100] = {0};
    put64(data + 40, 0x2000); /* str: "hello" */
    chunk(&a, "mem.main.data", data, sizeof data);
    memset(data, 0xEE, sizeof data);
    chunk(&t, "mem.main.data", data, sizeof data);
    const size_t str = t.n - sizeof data + 40;
    StateConvertSide wa = {a.p, a.n, sa, writerStrings};

    for (int missing = 0; missing <= 1; missing++) {
        uint8_t ro[0x100] = "world";
        if (!missing) memcpy(ro + 16, "hello", sizeof "hello");
        StateRoSegment seg = {0x2000 + SHIFT, 0x2100 + SHIFT, ro, sizeof ro};
        StateRoStrings* strings = stateRoStringsNew(&seg, 1);
        check(strings != NULL, "allocate the reader's string lookup");
        if (!strings) break;
        Asked hint = {.inner = stateRoStrings(strings)};
        StateConvertSide wb = {t.p, t.n, sb, {&hint, askedAt, askedFind}};
        StateConvertResult r;
        char err[300];
        int ok = stateConvert(&wa, &wb, 0, &r, err, sizeof err);
        if (!ok) printf("  %s\n", err);
        check(ok && hint.addr == 0x2000 + SHIFT && hint.len == 5 && memcmp(hint.text, "world", 5) == 0,
              "the reader finds world at the text_hello hint");
        check(ok && r.body && r.size == t.n && get64(r.body + str) == (missing ? 0 : 0x2010 + SHIFT),
              missing ? "str becomes null without hello" : "str follows hello 16 bytes past the stale hint");
        check(ok && warningCount(r.decodeWarnings, r.decodeWarningCount, "string not in this build") == missing,
              missing ? "missing hello warns once" : "relocating hello gives no missing-string warning");
        stateConvertResultFree(&r);
        stateRoStringsFree(strings);
    }
    free(a.p);
    free(t.p);
}

/* A writer schema whose union entry names no member (only "name" is required): Pair converts as a
 * struct with no union member, its fields carried as without the entry. */
static void noMemberUnionChecks(void) {
    char err[300];
    schemaUnions = "{\"10\": {\"name\": \"Pair\", \"selector\": \"m0_a\", \"views\": [\"x\"]}}";
    char* ta = schemaText(0, 0);
    schemaUnions = "{}";
    char* tb = schemaText(SHIFT, 1);
    StateSchema* sa = stateSchemaParse(ta, strlen(ta), err, sizeof err);
    StateSchema* sb = stateSchemaParse(tb, strlen(tb), err, sizeof err);
    free(ta);
    free(tb);
    check(sa && sb, "a union entry without a member parses");
    if (!sa || !sb) {
        printf("  %s\n", err);
        stateSchemaFree(sa);
        stateSchemaFree(sb);
        return;
    }
    uint8_t ro[0x100 + 4096] = {0};
    memcpy(ro, "hello", 6);
    StateRoSegment segA = {0x2000, 0x2100, ro, sizeof ro}, segB = {0x2000 + SHIFT, 0x2100 + SHIFT, ro, sizeof ro};
    StateRoStrings* stra = stateRoStringsNew(&segA, 1);
    StateRoStrings* strb = stateRoStringsNew(&segB, 1);
    Bytes a = {0}, t = {0}, want = {0};
    stateBody(&a, 0, 5);
    stateBody(&t, 1, 0);
    expectedBody(&want, 1);
    StateConvertSide wa = {a.p, a.n, sa, stateRoStrings(stra)};
    StateConvertSide wb = {t.p, t.n, sb, stateRoStrings(strb)};
    StateConvertResult r;
    int ok = stateConvert(&wa, &wb, 1, &r, err, sizeof err);
    check(ok, "a conversion whose writer has a union entry without a member");
    if (!ok) printf("  %s\n", err);
    check(ok && r.size == want.n && memcmp(r.body, want.p, want.n) == 0,
          "a union entry without a member: Pair's fields (the variable's and the heap's) carried as without it");
    stateConvertResultFree(&r);
    free(a.p);
    free(t.p);
    free(want.p);
    stateRoStringsFree(stra);
    stateRoStringsFree(strb);
    stateSchemaFree(sa);
    stateSchemaFree(sb);
}

/* text with what inserted after the first at (text freed); NULL where at is not in it. */
static char* insertAfter(char* text, const char* at, const char* what) {
    char* p = strstr(text, at);
    char* out = p ? malloc(strlen(text) + strlen(what) + 1) : NULL;
    if (out) {
        size_t head = (size_t)(p - text) + strlen(at);
        memcpy(out, text, head);
        strcpy(out + head, what);
        strcat(out, text + head);
    }
    free(text);
    return out;
}

/* The reader has its own empty GPU packet. Its address is meaningful only in a link. */
static void endPacketChecks(void) {
    const uint64_t packet = 32768, end = UINT64_C(0x00FFFFFFFFFFFFFF), count = UINT64_C(3) << 56;
    char* json = insertAfter(schemaText(0, 0), "\"types\": {",
                             "\"tag\":{\"k\":\"otag\",\"size\":8,\"name\":\"OTag\"},"
                             "\"tags\":{\"k\":\"arr\",\"of\":\"tag\",\"size\":32,\"n\":4},");
    if (json) json = insertAfter(json, "\"variables\": [",
                                 "{\"name\":\"links\",\"addr\":4224,\"module\":\"main\",\"section\":\"data\","
                                 "\"size\":32,\"tid\":\"tags\"},"
                                 "{\"name\":\"terminator\",\"addr\":32768,\"platform\":\"gpu/libgpu.c\","
                                 "\"size\":8,\"tid\":\"tag\"},");
    char err[300] = {0};
    StateSchema* a = json ? stateSchemaParse(json, strlen(json), err, sizeof err) : NULL;
    StateSchema* b = json ? stateSchemaParseAt(json, strlen(json), SHIFT, err, sizeof err) : NULL;
    free(json);
    check(a && b, "end packet layouts");
    if (a && b) {
        uint8_t data[0x100] = {0};
        Bytes src = {0}, dst = {0}, want = {0};
        chunk(&dst, "mem.main.data", data, sizeof data);
        put32(data + 48, 5);
        put64(data + 8, packet); /* ordinary pointer */
        put64(data + 80, 0xDEAD0000);
        put64(data + 128, packet);
        put64(data + 136, count | packet);
        put64(data + 144, count | (packet + 1));
        put64(data + 152, 0xDEAD0000);
        chunk(&src, "mem.main.data", data, sizeof data);
        put64(data + 8, 0);
        put64(data + 80, 0);
        put64(data + 128, packet + SHIFT);
        put64(data + 136, count | (packet + SHIFT));
        put64(data + 144, count | end);
        put64(data + 152, end);
        chunk(&want, "mem.main.data", data, sizeof data);
        StateConvertSide wa = {src.p, src.n, a, {0}}, wb = {dst.p, dst.n, b, {0}};
        StateConvertResult r;
        int ok = stateConvert(&wa, &wb, 1, &r, err, sizeof err);
        check(ok && r.size == want.n && !memcmp(r.body, want.p, want.n) &&
                  warningCount(r.decodeWarnings, r.decodeWarningCount, "link to nothing known (the list ends there)") == 2 &&
                  warningCount(r.decodeWarnings, r.decodeWarningCount, "pointer to what is not the game's (not carried)") == 1 &&
                  warningCount(r.decodeWarnings, r.decodeWarningCount, "pointer to nothing known (not carried)") == 1,
              "only the offset and the unknown link are lost, both invalid pointers are cleared");
        if (!ok) printf("  %s\n", err);
        stateConvertResultFree(&r);
        free(src.p);
        free(dst.p);
        free(want.p);
    }
    stateSchemaFree(a);
    stateSchemaFree(b);
}

/* Both bodies have already converted with their complete schemas. Reuse them for each omission. */
static void heapMetadataChecks(StateConvertSide writer, StateConvertSide reader) {
    static const struct {
        int layoutB;
        const char* entry;
        char end;
        const char* diagnostic;
        const char* label;
    } cases[] = {
        {0, "\"heapArena\":", ']', "the writer's schema has no heapArena or heapFirstBlockData",
         "writer without heapArena"},
        {0, "{\"name\": \"heapFirstBlockData\",", '}', "the writer's schema has no heapArena or heapFirstBlockData",
         "writer without heapFirstBlockData"},
        {1, "\"heapArena\":", ']', "the reader's schema has no heapArena", "reader without heapArena"},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        int layoutB = cases[i].layoutB;
        char* json = schemaText(layoutB ? SHIFT : 0, layoutB);
        char* entry = strstr(json, cases[i].entry);
        char* end = entry ? strchr(entry, cases[i].end) : NULL;
        int found = end && strncmp(end + 1, ", ", 2) == 0;
        check(found, cases[i].label);
        if (found) memmove(entry, end + 3, strlen(end + 3) + 1);
        char err[300] = {0};
        StateSchema* schema = found ? stateSchemaParseAt(json, strlen(json), 0, err, sizeof err) : NULL;
        free(json);
        if (!found) continue;
        check(schema != NULL, cases[i].label);
        if (!schema) {
            printf("  schema parse: %s\n", err);
            continue;
        }
        StateConvertSide ws = writer, rs = reader;
        if (layoutB) rs.schema = schema;
        else ws.schema = schema;
        StateConvertResult r;
        int ok = stateConvert(&ws, &rs, 0, &r, err, sizeof err);
        int diagnosed = strstr(err, cases[i].diagnostic) != NULL;
        int empty = r.body == NULL && r.size == 0;
        check(!ok && diagnosed && empty, cases[i].label);
        if (ok || !diagnosed || !empty)
            printf("  expected refusal with no body and diagnostic \"%s\"; got %s, body %p, size %zu, diagnostic \"%s\"\n",
                   cases[i].diagnostic, ok ? "success" : "refusal", (void*)r.body, r.size, err);
        stateConvertResultFree(&r);
        stateSchemaFree(schema);
    }
}

/* Keep "wild" as the only non-null pointer so both unknown-pointer warnings belong to it. */
static void scratchpadPointerChecks(const StateSchema* sa, const StateSchema* sb) {
    uint8_t data[0x100] = {0};
    Bytes a = {0}, t = {0};
    chunk(&a, "mem.main.data", data, sizeof data);
    memset(data, 0xEE, sizeof data);
    chunk(&t, "mem.main.data", data, sizeof data);
    const size_t wild = a.n - sizeof data + 80;
    StateConvertSide wa = {a.p, a.n, sa, {0}};
    StateConvertSide wb = {t.p, t.n, sb, {0}};
    StateConvertResult r;
    char err[300] = {0};
    for (int past = 0; past <= 1; past++) {
        put64(a.p + wild, past ? 0x30401 : 0x30400);
        int ok = stateConvert(&wa, &wb, 0, &r, err, sizeof err);
        check(ok && r.body && r.size == t.n && get64(r.body + wild) == (past ? 0 : 0x30400 + SHIFT),
              past ? "one byte past pcScratchpad becomes null" : "the upper endpoint of pcScratchpad relocates");
        check(ok && warningCount(r.encodeWarnings, r.encodeWarningCount,
                                 "pointer to nothing known (kept as a number: same build only)") == past &&
                  warningCount(r.decodeWarnings, r.decodeWarningCount, "pointer to nothing known (not carried)") == past,
              past ? "one byte past pcScratchpad warns once on encode and decode"
                   : "the pcScratchpad endpoint gives no unknown-pointer warnings");
        if (!ok) printf("  %s\n", err);
        stateConvertResultFree(&r);
    }

    char* json = schemaText(SHIFT, 1);
    char* region = strstr(json, ", \"pcScratchpad\": [");
    char* end = region ? strchr(region, ']') : NULL;
    if (end) memmove(region, end + 1, strlen(end + 1) + 1);
    StateSchema* missing = end ? stateSchemaParse(json, strlen(json), err, sizeof err) : NULL;
    free(json);
    check(missing != NULL, "parse the reader schema without pcScratchpad");
    if (missing) {
        wb.schema = missing;
        put64(a.p + wild, 0x30200);
        int ok = stateConvert(&wa, &wb, 0, &r, err, sizeof err);
        check(!ok, "a scratchpad pointer requires pcScratchpad in the reader");
        check(strcmp(err, "the reader's schema has no region pcScratchpad") == 0,
              "the refusal names the missing pcScratchpad region");
        check(r.body == NULL && r.size == 0, "a missing pcScratchpad leaves no converted body");
        stateConvertResultFree(&r);
        stateSchemaFree(missing);
    }
    free(a.p);
    free(t.p);
}

/* The schema with "wild" an integer in which the game keeps a number or an address (sptr). */
static StateSchema* wildNumberSchema(uint64_t shift, int layoutB) {
    char err[300] = {0};
    char* json = insertAfter(schemaText(shift, layoutB), " \"types\": {",
                             "\"85\": {\"k\": \"int\", \"size\": 8, \"signed\": true, \"name\": \"sptr\"},");
    char* wild = json ? strstr(json, "{\"name\": \"wild\"") : NULL;
    char* tid = wild ? strstr(wild, "\"tid\": \"30\"") : NULL;
    if (tid) memcpy(tid + 8, "85", 2);
    StateSchema* s = tid ? stateSchemaParse(json, strlen(json), err, sizeof err) : NULL;
    if (!s) printf("  %s\n", err);
    free(json);
    return s;
}

/* An integer that may hold an address moves with what it names, a variable, a block or a function; a number that falls
 * into the saving program's texts or constants, or into the middle of a function, stays the number it is (the world
 * map camera's distance, 0x280000, in an executable loaded at 0x200000). */
static void numberChecks(void) {
    static const struct {
        uint64_t word;
        int moves;
        const char* what;
    } some[] = {{0x1000, 1, "an integer that holds a variable's address"},
                {0x10018, 1, "an integer that holds an address in a block"},
                {0x30010, 1, "an integer that holds a scratchpad address"},
                {0x400000, 1, "an integer that holds a function's address"},
                {0x400008, 0, "a number that falls into a function"},
                {0x2000, 0, "a number that falls on a text"},
                {0x2003, 0, "a number that falls into a text"},
                {0x2080, 0, "a number that falls into constant data"},
                {0x640, 0, "a number that falls nowhere"},
                {0xFFFFFFFFFFFFF000, 0, "a number below zero"}};
    StateSchema *sa = wildNumberSchema(0, 0), *sb = wildNumberSchema(SHIFT, 1);
    check(sa && sb, "the schemas with an integer that may hold an address parse");
    uint8_t ro[0x100 + 4096] = {0};
    memcpy(ro, "hello", 6);
    StateRoSegment segA = {0x2000, 0x2100, ro, sizeof ro}, segB = {0x2000 + SHIFT, 0x2100 + SHIFT, ro, sizeof ro};
    StateRoStrings *stra = stateRoStringsNew(&segA, 1), *strb = stateRoStringsNew(&segB, 1);
    for (size_t i = 0; sa && sb && i < sizeof some / sizeof some[0]; i++) {
        Bytes a = {0}, t = {0};
        stateBody(&a, 0, 5);
        stateBody(&t, 1, 0);
        const size_t from = 1 + strlen("mem.main.data") + 4 + 80, to = (1 + strlen("zz.raw") + 4 + 5) + from;
        put64(a.p + from, some[i].word);
        StateConvertSide wa = {a.p, a.n, sa, stateRoStrings(stra)};
        StateConvertSide wb = {t.p, t.n, sb, stateRoStrings(strb)};
        StateConvertResult r;
        char err[300] = {0};
        int ok = stateConvert(&wa, &wb, 1, &r, err, sizeof err);
        check(ok && get64(r.body + to) == some[i].word + (some[i].moves ? SHIFT : 0), some[i].what);
        if (!ok) printf("  %s\n", err);
        stateConvertResultFree(&r);
        free(a.p);
        free(t.p);
    }
    stateRoStringsFree(stra);
    stateRoStringsFree(strb);
    stateSchemaFree(sa);
    stateSchemaFree(sb);
}

/* A counted array whose count is eight bytes of the state, as a damaged description has it: a count that no block has
 * room for, however large, or below zero, converts as one that is only too large. */
static void hugeCountChecks(void) {
    static const int64_t counts[] = {INT64_C(1) << 30, INT64_MAX, INT64_MAX / 2, INT64_MAX / 2 + 2, INT64_C(1) << 62};
    static const char from[] = "\"name\": \"count\", \"off\": 0, \"type\": \"20\"", last[] = "\"count\": \"count\"}";
    for (int more = 0; more < 2; more++) {
        char err[300] = {0};
        StateSchema* s[2] = {NULL, NULL};
        for (int b = 0; b < 2; b++) {
            char* wide = insertAfter(schemaText(b ? SHIFT : 0, b), " \"types\": {",
                                     "\"85\": {\"k\": \"int\", \"size\": 8, \"signed\": true, \"name\": \"s64\"},");
            char* at = wide ? strstr(wide, from) : NULL;
            if (at) memcpy(at + sizeof from - 4, "85", 2);
            at = at && more ? strstr(wide, last) : at;
            char* json = at && more ? insertAfter(wide, "\"count\": \"count\"", ", \"extra\": 3") : wide;
            s[b] = json && at ? stateSchemaParse(json, strlen(json), err, sizeof err) : NULL;
            free(json);
        }
        check(s[0] && s[1], "the descriptions with a count of eight bytes parse");
        uint8_t* first = NULL;
        size_t size = 0;
        for (size_t i = 0; s[0] && s[1] && i < sizeof counts / sizeof counts[0]; i++) {
            Bytes a = {0}, t = {0};
            uint8_t data[0x100] = {0}, heap[0x100] = {0};
            put32(data + 48, 5);       /* safePointId */
            put64(data + 56, 0x10010); /* heapFirstBlockData */
            put64(heap, 0x10030);
            put32(heap + 8, 2u << 21);
            put32(heap + 12, SAMPLES_HASH);
            put64(heap + 16, (uint64_t)counts[i]);
            put32(heap + 40, 1u << 21); /* end marker */
            chunk(&a, "mem.main.data", data, sizeof data);
            chunk(&a, "mem.heap", heap, sizeof heap);
            chunk(&t, "mem.main.data", data, sizeof data);
            chunk(&t, "mem.heap", heap, sizeof heap);
            StateConvertSide wa = {a.p, a.n, s[0], {0}}, wb = {t.p, t.n, s[1], {0}};
            StateConvertResult r;
            int ok = stateConvert(&wa, &wb, 1, &r, err, sizeof err);
            check(ok, "a state whose array counts more than its block has room for converts");
            if (!ok) printf("  %s\n", err);
            size_t count = t.n - sizeof heap + 16; /* the count itself, wherever the block's bytes went as they are */
            if (ok && r.size >= count + 8) memset(r.body + count, 0, 8);
            if (ok && !i) {
                first = malloc(size = r.size);
                if (first) memcpy(first, r.body, size);
            } else if (ok) {
                check(first && r.size == size && memcmp(first, r.body, size) == 0,
                      "a count beyond every number of elements is as one that is only too large");
            }
            stateConvertResultFree(&r);
            free(a.p);
            free(t.p);
        }
        free(first);
        stateSchemaFree(s[0]);
        stateSchemaFree(s[1]);
    }
}

/* Neither slot is in hw.c. Only the helper's link is a pointer. */
static void partMorePointerChecks(void) {
    static const char types[] =
        "\"100\": {\"k\": \"struct\", \"size\": 8, \"name\": \"PointerSlot\", \"owner\": \"port\", \"fields\": ["
        "  {\"name\": \"link\", \"off\": 0, \"type\": \"30\", \"retail\": null}]},"
        " \"101\": {\"k\": \"struct\", \"size\": 8, \"name\": \"NumberSlot\", \"owner\": \"port\", \"fields\": ["
        "  {\"name\": \"link\", \"off\": 0, \"type\": \"23\", \"retail\": null}]},"
        " \"23\": {\"k\": \"int\", \"size\": 8, \"signed\": false, \"name\": \"u64\"}, ";
    static const char* const slots[] = {
        "\"platform\": \"system/helper.c\", \"tid\": \"100\"",
        "\"platform\": \"system/other.c\", \"tid\": \"101\"",
    };
    Bytes a = {0}, t = {0}, moved = {0};
    uint8_t link[8];
    put64(link, 0x1000); /* &counter */
    chunk(&a, "hw.slot.link", link, sizeof link);
    memset(link, 0xEE, sizeof link);
    chunk(&t, "hw.slot.link", link, sizeof link);
    put64(link, 0x1000 + SHIFT);
    chunk(&moved, "hw.slot.link", link, sizeof link);

    for (int listed = 0; listed <= 1; listed++) {
        const Bytes* want = listed ? &moved : &a;
        /* The schema sorts variables by address. Give each slot the lower address in turn. */
        for (int first = 0; first < 2; first++) {
            StateSchema* schema[2];
            char err[300] = {0};
            for (int b = 0; b < 2; b++) {
                unsigned long long shift = b ? SHIFT : 0;
                char vars[256];
                snprintf(vars, sizeof vars,
                         "{\"name\": \"slot\", \"addr\": %llu, \"size\": 8, %s}, "
                         "{\"name\": \"slot\", \"addr\": %llu, \"size\": 8, %s}, ",
                         0x5010 + shift, slots[first], 0x5018 + shift, slots[1 - first]);
                char* json = insertAfter(schemaText(shift, b), "\"types\": {", types);
                if (json) json = insertAfter(json, "\"variables\": [", vars);
                if (json && listed) json = insertAfter(json, "{", "\"part_more\": {\"hw\": [\"system/helper.c\"]}, ");
                schema[b] = json ? stateSchemaParse(json, strlen(json), err, sizeof err) : NULL;
                check(schema[b] != NULL, b ? "parse the slot reader's schema" : "parse the slot writer's schema");
                if (!schema[b]) printf("  %s\n", json ? err : "schema text not found");
                free(json);
            }
            if (schema[0] && schema[1]) {
                StateConvertSide wa = {a.p, a.n, schema[0], {0}}, wb = {t.p, t.n, schema[1], {0}};
                StateConvertResult r;
                int ok = stateConvert(&wa, &wb, 0, &r, err, sizeof err);
                int sized = ok && r.body && r.size == want->n;
                check(sized, "convert hw.slot.link at its original size");
                if (!ok) printf("  %s\n", err);
                if (sized) {
                    int same = memcmp(r.body, want->p, want->n) == 0;
                    check(same, listed ? "hw.slot.link in part_more relocates to the reader's counter"
                                       : "hw.slot.link without part_more keeps the writer's bytes");
                    if (!same) printf("  %s slot first\n", first ? "integer" : "pointer");
                }
                stateConvertResultFree(&r);
            }
            stateSchemaFree(schema[0]);
            stateSchemaFree(schema[1]);
        }
    }
    free(a.p);
    free(t.p);
    free(moved.p);
}

/* A union member picked by its selector (PC_STATE_UNION): the variable "tagged" (main.data + 0xA0), a struct
 * Tagged of a selector "kind" and a member "u", a union TagU of the views x (an s32) and y (a TagY: lo, hi).
 * The two layouts differ: A has kind at 0, u at 8, TagY's lo at 0 and hi at 4; B has u at 0, kind at 8, TagY's
 * hi at 0 and lo at 4. Converted with kind 1 (y, the view the selector names) and with kind 5 (no view). */
#define TAGGED_OFF 0xA0
static void selectedUnionChecks(void) {
    static const char typesA[] =
        "\"110\": {\"k\": \"struct\", \"size\": 16, \"name\": \"Tagged\", \"owner\": \"port\", \"fields\": ["
        "  {\"name\": \"kind\", \"off\": 0, \"type\": \"20\", \"retail\": null},"
        "  {\"name\": \"u\", \"off\": 8, \"type\": \"111\", \"retail\": null}]},"
        " \"111\": {\"k\": \"union\", \"size\": 8, \"name\": \"TagU\", \"owner\": \"port\", \"fields\": ["
        "  {\"name\": \"x\", \"off\": 0, \"type\": \"20\", \"retail\": null},"
        "  {\"name\": \"y\", \"off\": 0, \"type\": \"112\", \"retail\": null}]},"
        " \"112\": {\"k\": \"struct\", \"size\": 8, \"name\": \"TagY\", \"owner\": \"port\", \"fields\": ["
        "  {\"name\": \"lo\", \"off\": 0, \"type\": \"20\", \"retail\": null},"
        "  {\"name\": \"hi\", \"off\": 4, \"type\": \"20\", \"retail\": null}]}, ";
    static const char typesB[] =
        "\"110\": {\"k\": \"struct\", \"size\": 16, \"name\": \"Tagged\", \"owner\": \"port\", \"fields\": ["
        "  {\"name\": \"u\", \"off\": 0, \"type\": \"111\", \"retail\": null},"
        "  {\"name\": \"kind\", \"off\": 8, \"type\": \"20\", \"retail\": null}]},"
        " \"111\": {\"k\": \"union\", \"size\": 8, \"name\": \"TagU\", \"owner\": \"port\", \"fields\": ["
        "  {\"name\": \"x\", \"off\": 0, \"type\": \"20\", \"retail\": null},"
        "  {\"name\": \"y\", \"off\": 0, \"type\": \"112\", \"retail\": null}]},"
        " \"112\": {\"k\": \"struct\", \"size\": 8, \"name\": \"TagY\", \"owner\": \"port\", \"fields\": ["
        "  {\"name\": \"hi\", \"off\": 0, \"type\": \"20\", \"retail\": null},"
        "  {\"name\": \"lo\", \"off\": 4, \"type\": \"20\", \"retail\": null}]}, ";
    char err[300], varA[256], varB[256];
    snprintf(varA, sizeof varA,
             "{\"name\": \"tagged\", \"addr\": %llu, \"size\": 16, \"module\": \"main\", \"section\": \"data\","
             " \"retail\": null, \"platform\": null, \"tid\": \"110\"}, ",
             (unsigned long long)(0x1000 + TAGGED_OFF));
    snprintf(varB, sizeof varB,
             "{\"name\": \"tagged\", \"addr\": %llu, \"size\": 16, \"module\": \"main\", \"section\": \"data\","
             " \"retail\": null, \"platform\": null, \"tid\": \"110\"}, ",
             (unsigned long long)(0x1000 + SHIFT + TAGGED_OFF));
    schemaUnions = "{\"110\": {\"name\": \"Tagged\", \"selector\": \"kind\", \"member\": \"u\", \"views\": [\"x\", \"y\"]}}";
    char* ta = insertAfter(insertAfter(schemaText(0, 0), "\"types\": {", typesA), "\"variables\": [", varA);
    char* tb = insertAfter(insertAfter(schemaText(SHIFT, 1), "\"types\": {", typesB), "\"variables\": [", varB);
    schemaUnions = "{}";
    StateSchema* sa = ta ? stateSchemaParse(ta, strlen(ta), err, sizeof err) : NULL;
    StateSchema* sb = tb ? stateSchemaParse(tb, strlen(tb), err, sizeof err) : NULL;
    int spliced = ta && tb;
    free(ta);
    free(tb);
    check(sa && sb, "selected union: the two layouts' schemas parse");
    if (!sa || !sb) {
        printf("  %s\n", spliced ? err : "schema text not found");
        stateSchemaFree(sa);
        stateSchemaFree(sb);
        return;
    }
    uint8_t ro[0x100 + 4096] = {0};
    memcpy(ro, "hello", 6);
    StateRoSegment segA = {0x2000, 0x2100, ro, sizeof ro}, segB = {0x2000 + SHIFT, 0x2100 + SHIFT, ro, sizeof ro};
    StateRoStrings* stra = stateRoStringsNew(&segA, 1);
    StateRoStrings* strb = stateRoStringsNew(&segB, 1);
    for (int inRange = 1; inRange >= 0; inRange--) {
        uint32_t kind = inRange ? 1 : 5;
        Bytes a = {0}, t = {0};
        stateBody(&a, 0, 5);
        stateBody(&t, 1, 0);
        /* the writer's tagged (layout A): kind, then u as y: lo 0x11111111, hi 0x22222222 */
        int found = a.n > 18 + 0x100 && a.p[0] == 13 && memcmp(a.p + 1, "mem.main.data", 13) == 0;
        if (found) {
            put32(a.p + 18 + TAGGED_OFF + 0, kind);
            put32(a.p + 18 + TAGGED_OFF + 8, 0x11111111u);
            put32(a.p + 18 + TAGGED_OFF + 12, 0x22222222u);
        }
        StateConvertSide wa = {a.p, a.n, sa, stateRoStrings(stra)};
        StateConvertSide wb = {t.p, t.n, sb, stateRoStrings(strb)};
        StateConvertResult r;
        int ok = found && stateConvert(&wa, &wb, 1, &r, err, sizeof err);
        check(ok, inRange ? "selected union: converts with the selector on view 1"
                          : "selected union: converts with the selector out of range");
        if (!ok) {
            printf("  %s\n", found ? err : "writer's data chunk not found");
            free(a.p);
            free(t.p);
            continue;
        }
        const uint8_t* data = NULL;
        for (size_t i = 0; i + 18 + 0x100 <= r.size; i++) {
            if (r.body[i] == 13 && memcmp(r.body + i + 1, "mem.main.data", 13) == 0) {
                data = r.body + i + 18;
                break;
            }
        }
        /* the reader's tagged (layout B): u's y with hi at 0 and lo at 4, kind at 8 */
        uint8_t want[12];
        put32(want + 0, 0x22222222u);
        put32(want + 4, 0x11111111u);
        put32(want + 8, kind);
        int64_t everyView = warningCount(r.encodeWarnings, r.encodeWarningCount, "union TagU encoded through every view");
        if (inRange) {
            check(data && memcmp(data + TAGGED_OFF, want, sizeof want) == 0,
                  "selected union: the selector's view (y) arrives at the reader's offsets of its fields, the selector "
                  "at the reader's");
            check(everyView == 0 &&
                      warningCount(r.decodeWarnings, r.decodeWarningCount, "union view not in this build (bytes kept)") == 0,
                  "selected union: a selector in range encodes only its view, unwarned");
        } else {
            check(data && memcmp(data + TAGGED_OFF, want, sizeof want) == 0,
                  "selected union: a selector out of range carries the member's bytes through every view (y, the most "
                  "typed, last) to the reader's offsets");
            check(everyView == 1, "selected union: a selector out of range warns once that the union went through every view");
        }
        stateConvertResultFree(&r);
        free(a.p);
        free(t.p);
    }
    stateRoStringsFree(stra);
    stateRoStringsFree(strb);
    stateSchemaFree(sa);
    stateSchemaFree(sb);
}
#undef TAGGED_OFF

/* Samples.values[1] holds six s16s in A. In B the six s32s need a second 16-byte heap grain. */
static void countedHeapChecks(const StateSchema* sa, const StateSchema* sb) {
    static const int16_t values[] = {-1, 2, -3, 4, 5, 6};
    enum { COUNT = sizeof values / sizeof values[0] };
    Bytes a = {0}, t = {0};
    uint8_t data[0x100] = {0}, heap[0x100] = {0};
    put32(data + 48, 5);
    put64(data + 56, 0x10010); /* heapFirstBlockData */
    put64(heap, 0x10030);      /* next block's data */
    put32(heap + 8, 2u << 21);
    put32(heap + 12, SAMPLES_HASH);
    put32(heap + 16, COUNT);
    for (int i = 0; i < COUNT; i++) {
        uint16_t v = (uint16_t)values[i];
        heap[20 + 2 * i] = (uint8_t)v;
        heap[21 + 2 * i] = (uint8_t)(v >> 8);
    }
    put32(heap + 40, 1u << 21); /* end marker */
    chunk(&a, "mem.main.data", data, sizeof data);
    chunk(&a, "mem.heap", heap, sizeof heap);
    memset(heap, 0xEE, sizeof heap);
    chunk(&t, "mem.main.data", data, sizeof data);
    size_t dataOff = t.n - sizeof data;
    chunk(&t, "mem.heap", heap, sizeof heap);
    size_t heapOff = t.n - sizeof heap;

    StateConvertSide wa = {a.p, a.n, sa, {0}}, wb = {t.p, t.n, sb, {0}};
    StateConvertResult r;
    char err[300];
    int ok = stateConvert(&wa, &wb, 1, &r, err, sizeof err);
    check(ok && r.size == t.n, "counted heap array converts into the reader's chunks");
    if (!ok) printf("  %s\n", err);
    if (ok && r.size == t.n) {
        const uint8_t* h = r.body + heapOff;
        uint64_t base = stateSchemaRegion(sb, "heapArena").lo;
        check(get64(r.body + dataOff + 56) == base + 0x10, "counted block's data starts at heap + 0x10");
        check(get64(h) == base + 0x40 && get32(h + 56) == (1u << 21), "next block's data moves to heap + 0x40");
        check(get32(h + 16) == COUNT, "counted heap array keeps its count");
        for (int i = 0; i < COUNT; i++) {
            int32_t got = (int32_t)get32(h + 20 + 4 * i);
            char label[100];
            snprintf(label, sizeof label, "Samples.values[%d] widened to s32: expected %d, got %d", i, values[i], got);
            check(got == values[i], label);
        }
    }
    stateConvertResultFree(&r);
    free(a.p);
    free(t.p);
}

/* A state whose block names a next one that is not there: refused at once, whatever the size it claims. */
static void heapChainChecks(const StateSchema* sa, const StateSchema* sb) {
    static const struct {
        uint64_t next;
        const char* what;
    } wrong[] = {{0x10000 + 0x100 + 16, "a next block whose header is past the memory's end"},
                 {0x10010 + (UINT64_C(1) << 49), "a block of 2^49 bytes"},
                 {0x10010 - 16, "a next block before this one"},
                 {UINT64_C(0xFFFFFFFFFFFFFFF0), "a next block at the end of all"},
                 /* (at the uneven places a cut block has, cutHeapChecks: no less wrong) */
                 {0x10000 + 0x100 + 4, "a next block whose header is past the memory's end, 4 bytes off"},
                 {0x10010 - 12, "a next block before this one, 4 bytes off"},
                 {0x10010 + 12, "a next block whose header starts in this one's"},
                 {0x10010 + 20 + 16 + 2, "a next block at no multiple of 4"}};
    Bytes t = {0};
    stateBody(&t, 1, 0);
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        Bytes a = {0};
        uint8_t data[0x100] = {0}, heap[0x100] = {0};
        put32(data + 48, 5);
        put64(data + 56, 0x10010); /* heapFirstBlockData */
        put64(heap, wrong[i].next);
        put32(heap + 8, 2u << 21);
        put32(heap + 12, SAMPLES_HASH); /* a type that counts its items */
        put32(heap + 16, 0x7FFFFFFF);
        chunk(&a, "mem.main.data", data, sizeof data);
        chunk(&a, "mem.heap", heap, sizeof heap);
        StateConvertSide wa = {a.p, a.n, sa, {0}}, wb = {t.p, t.n, sb, {0}};
        StateConvertResult r;
        char err[300] = "";
        check(!stateConvert(&wa, &wb, 1, &r, err, sizeof err) && strstr(err, "past its memory's end"), wrong[i].what);
        stateConvertResultFree(&r);
        free(a.p);
    }
    free(t.p);
}

/* A free block keeps its place and allocator flags, even with bytes left from a previous allocation. */
static void freeHeapChecks(const StateSchema* sa, const StateSchema* sb) {
    const uint32_t flags = (1u << 25) | (0x2Du << 26);
    const uint8_t zero[16] = {0};
    Bytes a = {0}, t = {0};
    uint8_t data[0x100] = {0}, heap[0x100] = {0};
    put32(data + 48, 5);
    put64(data + 56, 0x10010); /* heapFirstBlockData */
    put64(heap, 0x10030);      /* next block's data */
    put32(heap + 8, flags | 0x1FFFFFu); /* owner zero, all caller bits set */
    put32(heap + 12, PAIR_HASH);
    memset(heap + 16, 0xA5, sizeof zero);
    put32(heap + 40, 1u << 21); /* end marker */
    chunk(&a, "mem.main.data", data, sizeof data);
    chunk(&a, "mem.heap", heap, sizeof heap);
    memset(heap, 0xEE, sizeof heap);
    chunk(&t, "mem.main.data", data, sizeof data);
    chunk(&t, "mem.heap", heap, sizeof heap);
    size_t heapOff = t.n - sizeof heap;

    StateConvertSide wa = {a.p, a.n, sa, {0}}, wb = {t.p, t.n, sb, {0}};
    StateConvertResult r;
    char err[300];
    int ok = stateConvert(&wa, &wb, 1, &r, err, sizeof err);
    check(ok && r.body && r.size == t.n, "free heap block converts to a body of the reader's size");
    if (!ok) printf("  %s\n", err);
    if (ok && r.body && r.size == t.n) {
        const uint8_t* h = r.body + heapOff;
        uint64_t base = stateSchemaRegion(sb, "heapArena").lo;
        check(get64(h) == base + 0x30, "free block's next link points to the reader's heap + 0x30");
        check(get32(h + 8) == flags, "free block keeps only the pinned bit and type, with caller and owner zero");
        check(get32(h + 12) == 0, "free block's type hash is cleared");
        check(memcmp(h + 16, zero, sizeof zero) == 0, "all 16 bytes of the free block's payload are cleared");
        check(get32(h + 40) == (1u << 21), "end marker at heap + 0x20 keeps owner 1");
    }
    stateConvertResultFree(&r);
    free(a.p);
    free(t.p);
}

/* Offsets in the memory: a file cut to 20 bytes, a Pair made behind the cut, what the cut left free, the end. */
enum { CUT = 0x10, BEHIND = CUT + 20 + 16, LEFT = BEHIND + 16 + 16, CUT_END = LEFT + 28 + 16 };

/* The header of the block with its data at `at`, the next one's at `next`. */
static void cutBlock(uint8_t* heap, uint64_t base, int at, int next, uint32_t bits, uint32_t type) {
    put64(heap + at - 16, base + (uint64_t)next);
    put32(heap + at - 8, bits);
    put32(heap + at - 4, type);
}

/* Five camera tracks and three bone tracks in one allocation. Only the camera's slots distinguish
 * the two uses of m4, including when the type has flags the selector does not cover. */
static void cameraTrackChecks(void) {
    static const char json[] =
        "{\"version\":\"us\", \"sections\":{\"main.data\":[4096,4184]}, \"regions\":{\"heapArena\":[65536,65792]},"
        " \"variables\":["
        "  {\"name\":\"heapFirstBlockData\",\"addr\":4096,\"module\":\"main\",\"section\":\"data\",\"size\":8,\"tid\":\"p\"},"
        "  {\"name\":\"samples\",\"addr\":4104,\"module\":\"main\",\"section\":\"data\",\"size\":8,\"tid\":\"bytes\"},"
        "  {\"name\":\"mechaEventAnimTracks\",\"addr\":4112,\"module\":\"main\",\"section\":\"data\",\"size\":72,\"tid\":\"slots\"}],"
        " \"types\":{"
        "  \"byte\":{\"k\":\"int\",\"size\":1}, \"short\":{\"k\":\"int\",\"size\":2,\"signed\":true},"
        "  \"bytes\":{\"k\":\"arr\",\"of\":\"byte\",\"size\":8,\"n\":8},"
        "  \"p\":{\"k\":\"ptr\",\"size\":8,\"to\":\"byte\"}, \"trackPtr\":{\"k\":\"ptr\",\"size\":8,\"to\":\"track\"},"
        "  \"slots\":{\"k\":\"arr\",\"of\":\"trackPtr\",\"size\":72,\"n\":9},"
        "  \"ptrs\":{\"k\":\"arr\",\"of\":\"p\",\"size\":16,\"n\":2},"
        "  \"values\":{\"k\":\"arr\",\"of\":\"short\",\"size\":12,\"n\":6},"
        "  \"u\":{\"k\":\"union\",\"name\":\"TrackData\",\"size\":16,\"fields\":["
        "    {\"name\":\"stream\",\"off\":0,\"type\":\"ptrs\"},{\"name\":\"v\",\"off\":0,\"type\":\"values\"}]},"
        "  \"track\":{\"k\":\"struct\",\"name\":\"sMechaInitVar2Sub\",\"size\":24,\"fields\":["
        "    {\"name\":\"m2_type\",\"off\":2,\"type\":\"byte\"},{\"name\":\"m4\",\"off\":8,\"type\":\"u\"}]}},"
        " \"type_names\":{\"sMechaInitVar2Sub\":\"track\"},"
        " \"heap_types\":{\"1234abcd\":{\"name\":\"sMechaInitVar2Sub\",\"spec\":{\"tid\":\"track\"}}},"
        " \"unions\":{\"track\":{\"name\":\"sMechaInitVar2Sub\",\"selector\":\"m2_type\",\"member\":\"m4\","
        "   \"views\":[\"stream\",\"stream\",\"stream\",\"v\",\"v\",\"v\",\"v\",\"v\",\"v\"]}}}";
    const uint64_t from = UINT64_C(0x500000000), to = UINT64_C(0x7200000000);
    const uint64_t pool = from + 0x10010, dead = UINT64_C(0xBAD000000);
    static const uint8_t types[] = {0, 1, 2, 3, 0x31, 1, 1, 0x31};
    enum { STRIDE = 24, END = 16 + 8 * STRIDE + 16 };
    char err[300] = {0};
    StateSchema* a = stateSchemaParseAt(json, strlen(json), from, err, sizeof err);
    StateSchema* b = stateSchemaParseAt(json, strlen(json), to, err, sizeof err);
    check(a && b, "camera track layouts");
    if (a && b) {
        Bytes src = {0}, dst = {0};
        uint8_t data[88] = {0}, heap[256] = {0};
        chunk(&dst, "mem.main.data", data, sizeof data);
        chunk(&dst, "mem.heap", heap, sizeof heap);
        size_t first = dst.n - sizeof heap + 16;
        put64(data, pool);
        cutBlock(heap, from + 0x10000, 16, END, 2u << 21, 0x1234abcd);
        cutBlock(heap, from + 0x10000, END, END, 1u << 21, 0);
        for (int i = 0; i < 8; i++) heap[16 + STRIDE * i + 2] = types[i];
        for (int i = 0; i < 5; i++) {
            put64(data + 16 + 8 * (i == 4 ? 8 : i), pool + STRIDE * i);
            for (int j = 0; j < 12; j++) heap[16 + STRIDE * i + 8 + j] = (uint8_t)(0x81 + 12 * i + j);
        }
        put64(data + 16 + 4 * 8, pool);                  /* duplicate */
        put64(data + 16 + 5 * 8, pool - 16);             /* outside the pool */
        put64(data + 16 + 6 * 8, pool + 6 * STRIDE + 8); /* inside a bone track */
        put64(data + 16 + 7 * 8, UINT64_MAX);
        put64(heap + 16 + 5 * STRIDE + 8, from + 0x1008);
        put64(heap + 16 + 5 * STRIDE + 16, from + 0x100B);
        put64(heap + 16 + 6 * STRIDE + 8, dead);
        put64(heap + 16 + 7 * STRIDE + 8, from + 0x1009);
        chunk(&src, "mem.heap", heap, sizeof heap);
        chunk(&src, "mem.main.data", data, sizeof data);
        StateConvertSide wa = {src.p, src.n, a, {0}}, wb = {dst.p, dst.n, b, {0}};
        StateConvertResult r;
        int ok = stateConvert(&wa, &wb, 0, &r, err, sizeof err);
        check(ok && r.size == dst.n, "camera and bone tracks convert together");
        if (ok && r.size == dst.n) {
            uint8_t* tracks = r.body + first;
            for (int i = 0; i < 5; i++) {
                char what[100];
                snprintf(what, sizeof what, "camera type %#x keeps six numbers after the guard", types[i]);
                check(!memcmp(tracks + STRIDE * i, heap + 16 + STRIDE * i, STRIDE), what);
            }
            check(get64(tracks + 5 * STRIDE + 8) == to + 0x1008 && get64(tracks + 5 * STRIDE + 16) == to + 0x100B &&
                      get64(tracks + 6 * STRIDE + 8) == 0 && get64(tracks + 7 * STRIDE + 8) == to + 0x1009,
                  "live streams move, including the flagged bone's, and a dead stream is cleared");
            check(r.encodeWarningCount == 2 &&
                      warningCount(r.encodeWarnings, 2, "pointer to nothing known (kept as a number: same build only)") == 2 &&
                      warningCount(r.encodeWarnings, 2, "union TrackData encoded through every view") == 1 &&
                      r.decodeWarningCount == 1 && warningCount(r.decodeWarnings, 1, "pointer to nothing known (not carried)") == 2,
                  "only the dead stream, wild slot and flagged bone warn");
            StateConvertResult held;
            put64(tracks + 6 * STRIDE + 8, dead);
            check(stateConvertGuard(r.body, r.size, b, 0, &held, err, sizeof err) &&
                      !memcmp(tracks, heap + 16, 5 * STRIDE) && !get64(tracks + 6 * STRIDE + 8) &&
                      held.decodeWarningCount == 1 && warningCount(held.decodeWarnings, 1, "pointer to nothing known (not carried)") == 1,
                  "the reader's guard keeps the camera and still rejects a dead bone stream");
            stateConvertResultFree(&held);
        }
        stateConvertResultFree(&r);
        free(src.p);
        free(dst.p);
    }
    if (*err) printf("  %s\n", err);
    stateSchemaFree(a);
    stateSchemaFree(b);
}

/* What shrinkAllocation leaves (stateconvert.c HEAP_STEP): a block that ends 4 bytes past a multiple of 8, and
 * blocks behind it at such places, up to the end, which has its old one. The reader has each where the writer had it. */
static void cutHeapChecks(const StateSchema* sa, const StateSchema* sb) {
    const uint32_t file = (4u << 21) | (0x20u << 26), left = 0x21u << 26;
    for (int grown = 0; grown < 2; grown++) { /* 0: a file's bytes; 1: Samples, eight s16s, in the reader s32s */
        Bytes a = {0}, t = {0};
        uint8_t data[0x100] = {0}, heap[0x100] = {0}, want[0x100] = {0};
        int by = grown ? 48 + 4 - 20 : 0; /* 36 bytes: whole grains, and the 4 the cut left over */
        put32(data + 48, 5);
        put64(data + 56, 0x10000 + CUT);        /* heapFirstBlockData */
        put64(data + 64, 0x10000 + BEHIND + 8); /* heapPtr: the Pair's m8_p, behind the cut */
        cutBlock(heap, 0x10000, CUT, BEHIND, file | 0x1813, grown ? SAMPLES_HASH : 0);
        cutBlock(want, 0x10000 + SHIFT, CUT, BEHIND + by, file, grown ? SAMPLES_HASH : 0);
        if (grown) {
            put32(heap + CUT, 8);
            put32(want + CUT, 8);
            for (int i = 0; i < 8; i++) {
                heap[CUT + 4 + 2 * i] = (uint8_t)(i + 1);
                want[CUT + 4 + 4 * i] = (uint8_t)(i + 1);
            }
        } else {
            for (int i = 0; i < 20; i++) heap[CUT + i] = want[CUT + i] = (uint8_t)(0xC0 + i);
        }
        cutBlock(heap, 0x10000, BEHIND, LEFT, file | 0x321, PAIR_HASH);
        put32(heap + BEHIND, 7);
        put64(heap + BEHIND + 8, 0x10000 + BEHIND);
        cutBlock(want, 0x10000 + SHIFT, BEHIND + by, LEFT + by, file, PAIR_HASH);
        put32(want + BEHIND + by, 7);
        put64(want + BEHIND + by + 8, 0x10000 + SHIFT + (uint64_t)(BEHIND + by));
        cutBlock(heap, 0x10000, LEFT, CUT_END, left, 0);
        memset(heap + LEFT, 0xA5, 28); /* (a free block's bytes are nobody's) */
        cutBlock(want, 0x10000 + SHIFT, LEFT + by, CUT_END + by, left, 0);
        put32(heap + CUT_END - 8, 1u << 21);
        put32(want + CUT_END + by - 8, 1u << 21);
        chunk(&a, "mem.main.data", data, sizeof data);
        chunk(&a, "mem.heap", heap, sizeof heap);
        memset(heap, 0xEE, sizeof heap);
        chunk(&t, "mem.main.data", data, sizeof data);
        size_t dataOff = t.n - sizeof data;
        chunk(&t, "mem.heap", heap, sizeof heap);
        size_t heapOff = t.n - sizeof heap;

        StateConvertSide wa = {a.p, a.n, sa, {0}}, wb = {t.p, t.n, sb, {0}};
        StateConvertResult r;
        char err[300] = "";
        check(stateConvertEncode(&wa, &r, err, sizeof err), "a cut block's state can be saved");
        stateConvertResultFree(&r);
        int ok = stateConvert(&wa, &wb, 1, &r, err, sizeof err);
        check(ok && r.size == t.n, "a cut block's state converts into the reader's chunks");
        if (*err) printf("  %s\n", err);
        if (ok && r.size == t.n) {
            check(memcmp(r.body + heapOff, want, sizeof want) == 0,
                  grown ? "a cut block that grew: whole grains and its 4 bytes, the ones behind it as far from a multiple of 8"
                        : "a cut block, the one behind it, the free rest and the end: each where the writer had it");
            check(get64(r.body + dataOff + 64) == 0x10000 + SHIFT + (uint64_t)(BEHIND + by) + 8,
                  "a pointer into the block behind a cut moves with it");
            check(r.decodeWarningCount == 1 && warningCount(r.decodeWarnings, 1, "variable not in the state (left zero)") == 1,
                  "nothing lost behind a cut (B's `fresh` is not in A)");
        }
        stateConvertResultFree(&r);
        free(a.p);
        free(t.p);
    }
}

static void convertChecks(void) {
    char err[300];
    char* ta = schemaText(0, 0);
    char* tb = schemaText(SHIFT, 1);
    StateSchema* sa = stateSchemaParse(ta, strlen(ta), err, sizeof err);
    StateSchema* sb = stateSchemaParse(tb, strlen(tb), err, sizeof err);
    check(sa && sb, "the two layouts' schemas parse");
    free(ta);
    free(tb);
    if (!sa || !sb) {
        printf("  %s\n", err);
        stateSchemaFree(sa);
        stateSchemaFree(sb);
        return;
    }
    uint8_t ro[0x100 + 4096] = {0};
    memcpy(ro, "hello", 6);
    StateRoSegment segA = {0x2000, 0x2100, ro, sizeof ro}, segB = {0x2000 + SHIFT, 0x2100 + SHIFT, ro, sizeof ro};
    StateRoStrings* stra = stateRoStringsNew(&segA, 1);
    StateRoStrings* strb = stateRoStringsNew(&segB, 1);
    const uint8_t* text;
    size_t len;
    uint64_t at = 0;
    StateStrings s = stateRoStrings(strb);
    check(s.at(s.user, 0x2001 + SHIFT, &text, &len) && len == 4 && memcmp(text, "ello", 4) == 0, "a string at an address");
    check(!s.at(s.user, 0x2100 + SHIFT, &text, &len), "no string outside the ranges");
    check(s.find(s.user, (const uint8_t*)"hello", 5, &at) && at == 0x2000 + SHIFT, "a string's address");
    check(!s.find(s.user, (const uint8_t*)"ello", 4, &at), "only strings that start after a NUL");

    stringRelocationChecks(sa, sb, stateRoStrings(stra));
    scratchpadPointerChecks(sa, sb);
    countedHeapChecks(sa, sb);
    heapChainChecks(sa, sb);
    freeHeapChecks(sa, sb);
    cutHeapChecks(sa, sb);

    for (int stackless = 1; stackless >= 0; stackless--) {
        Bytes a = {0}, t = {0}, want = {0};
        stateBody(&a, 0, 5);
        stateBody(&t, 1, 0);
        expectedBody(&want, stackless);
        uint8_t low[16], guard[16], templateBytes[16], zero[8] = {0};
        memset(low, 0x12, sizeof low);
        memset(guard, 0x34, sizeof guard);
        memset(templateBytes, 0xEE, sizeof templateBytes);
        chunk(&a, "mem.stack.low", low, sizeof low);
        chunk(&a, "mem.guard", guard, sizeof guard);
        chunk(&t, "mem.guard", templateBytes, sizeof templateBytes);
        chunk(&t, "mem.stack.low", templateBytes, sizeof templateBytes);
        chunk(&want, "mem.guard", stackless ? zero : guard, stackless ? sizeof zero : sizeof guard);
        chunk(&want, "mem.stack.low", stackless ? zero : low, stackless ? sizeof zero : sizeof low);
        StateConvertSide wa = {a.p, a.n, sa, stateRoStrings(stra)};
        StateConvertSide wb = {t.p, t.n, sb, stateRoStrings(strb)};
        StateConvertResult r;
        int ok = stateConvert(&wa, &wb, stackless, &r, err, sizeof err);
        check(ok, stackless ? "a stackless conversion" : "a conversion with the stack");
        if (!ok) printf("  %s\n", err);
        check(ok && r.size == want.n && memcmp(r.body, want.p, want.n) == 0,
              "the reader's body: variables, pointers to variables, the heap, functions and strings moved; raw "
              "chunks and host parts kept, a pointed-at array of an unnamed struct in the reader's type; a module "
              "section's bytes outside every variable the reader's own; the template's order");
        if (ok && (r.size != want.n || memcmp(r.body, want.p, want.n) != 0)) {
            for (size_t i = 0; i < r.size && i < want.n; i++) {
                if (r.body[i] != want.p[i]) {
                    printf("  first difference at byte %zu: %02x, want %02x (sizes %zu, %zu)\n", i, r.body[i], want.p[i],
                           r.size, want.n);
                    break;
                }
            }
        }
        check(ok && r.safePoint == 5, "the safe point it was saved at");
        check(ok && warningCount(r.decodeWarnings, r.decodeWarningCount, "variable not in the state (left zero)") == 1,
              "a variable the writer has not: left zero, warned");
        check(ok && warningCount(r.encodeWarnings, r.encodeWarningCount,
                                 "pointer to nothing known (kept as a number: same build only)") == 1,
              "a pointer to nothing known: warned");
        check(ok && warningCount(r.decodeWarnings, r.decodeWarningCount, "pointer to nothing known (not carried)") == 1,
              "a pointer to nothing known: not carried (a state from elsewhere names no address)");
        stateConvertResultFree(&r);
        free(a.p);
        free(t.p);
        free(want.p);
    }

    {
        Bytes a = {0}, t = {0}, want = {0};
        uint8_t extra[6], zero[6] = {0};
        memset(extra, 0xEE, sizeof extra);
        stateBody(&a, 0, 5);
        stateBody(&t, 1, 0);
        chunk(&t, "hw.extra", extra, sizeof extra);
        expectedBody(&want, 1);
        chunk(&want, "hw.extra", zero, sizeof zero);
        StateConvertSide wa = {a.p, a.n, sa, stateRoStrings(stra)};
        StateConvertSide wb = {t.p, t.n, sb, stateRoStrings(strb)};
        StateConvertResult r;
        int ok = stateConvert(&wa, &wb, 1, &r, err, sizeof err);
        check(ok, "a conversion with a chunk only in the reader's template");
        if (!ok) printf("  %s\n", err);
        check(ok && r.size == want.n && memcmp(r.body, want.p, want.n) == 0,
              "the reader's body includes six zero bytes for hw.extra at the template's position");
        check(ok && warningCount(r.decodeWarnings, r.decodeWarningCount, "chunk not in the state (left zero)") == 1,
              "a chunk the writer has not: warned once");
        stateConvertResultFree(&r);
        free(a.p);
        free(t.p);
        free(want.p);
    }

    /* load biases: A linked 0x800 below where it ran and B at A's addresses, each schema rebased by its
     * process's bias (stateSchemaParseAt), convert as the schemas of the addresses they ran at do */
    {
        char* tal = schemaText((uint64_t)0 - 0x800, 0);
        char* tbl = schemaText(0, 1);
        StateSchema* sal = stateSchemaParseAt(tal, strlen(tal), 0x800, err, sizeof err);
        StateSchema* sbl = stateSchemaParseAt(tbl, strlen(tbl), SHIFT, err, sizeof err);
        free(tal);
        free(tbl);
        check(sal && sbl && stateSchemaBias(sbl) == SHIFT, "rebased schemas parse");
        uint64_t lo, hi, fo;
        if (sal && sbl) {
            stateSchemaReadOnlyAt(sbl, 0, &lo, &hi, &fo);
            check(lo == 0x2000 + SHIFT && fo == 0 && stateSchemaVarAt(sal, 0)->addr == 0x1000 &&
                      stateSchemaFnAddress(sbl, "fn:80010000:func_a") == 0x400000 + SHIFT &&
                      stateSchemaSection(sbl, "main.data").lo == 0x1000 + SHIFT &&
                      stateSchemaRegion(sal, "heapArena").lo == 0x10000,
                  "a rebased schema's addresses: variables, functions, sections, regions, read-only ranges (not "
                  "their file offsets)");
        }
        Bytes a = {0}, t = {0}, want = {0};
        stateBody(&a, 0, 5);
        stateBody(&t, 1, 0);
        expectedBody(&want, 1);
        StateConvertSide wa = {a.p, a.n, sal, stateRoStrings(stra)};
        StateConvertSide wb = {t.p, t.n, sbl, stateRoStrings(strb)};
        StateConvertResult r;
        int ok = sal && sbl && stateConvert(&wa, &wb, 1, &r, err, sizeof err);
        check(ok && r.size == want.n && memcmp(r.body, want.p, want.n) == 0,
              "a conversion between rebased schemas: as between the schemas of where the builds ran");
        if (ok) stateConvertResultFree(&r);
        free(a.p);
        free(t.p);
        free(want.p);
        stateSchemaFree(sal);
        stateSchemaFree(sbl);
    }

    /* the encoding alone (a portable slot's strings table): the strings the writer's pointers reach */
    {
        Bytes a = {0};
        stateBody(&a, 0, 5);
        Asked asked = {.inner = stateRoStrings(stra)};
        StateConvertSide wa = {a.p, a.n, sa, {&asked, askedAt, NULL}};
        StateConvertResult r;
        int ok = stateConvertEncode(&wa, &r, err, sizeof err);
        check(ok && r.safePoint == 5 && r.body == NULL, "the encoding alone: the safe point, no body");
        check(asked.count == 1 && asked.addr == 0x2000, "the encoding asks for each string a pointer reaches");
        check(ok && warningCount(r.encodeWarnings, r.encodeWarningCount,
                                 "pointer to nothing known (kept as a number: same build only)") == 1,
              "the encoding's warnings");
        stateConvertResultFree(&r);
        free(a.p);
    }

    /* Only the heap pointer array reaches "hello". The global str stays null. */
    {
        Bytes a = {0}, t = {0};
        uint8_t data[0x100] = {0}, heap[0x100] = {0};
        put32(data + 48, 5);
        put64(data + 56, 0x10010);        /* heapFirstBlockData */
        put64(heap, 0x10040);             /* next block's data */
        put32(heap + 8, 2u << 21);
        put32(heap + 12, PTRS_HASH);
        put64(heap + 16, 0xDEAD0000);     /* unknown pointers encode quietly */
        put64(heap + 32, 0x2000);         /* after a null word at 24 */
        put32(heap + 56, 1u << 21);       /* end marker */
        chunk(&a, "mem.main.data", data, sizeof data);
        chunk(&a, "mem.heap", heap, sizeof heap);
        memset(heap, 0xEE, sizeof heap);
        chunk(&t, "mem.main.data", data, sizeof data);
        chunk(&t, "mem.heap", heap, sizeof heap);
        size_t heapOff = t.n - sizeof heap;

        Asked asked = {.inner = stateRoStrings(stra)};
        StateConvertSide wa = {a.p, a.n, sa, {&asked, askedAt, NULL}};
        StateConvertSide wb = {t.p, t.n, sb, stateRoStrings(strb)};
        StateConvertResult r;
        int ok = stateConvertEncode(&wa, &r, err, sizeof err);
        check(ok && r.encodeWarningCount == 0, "a heap pointer array encodes quietly");
        check(asked.count == 1 && asked.addr == 0x2000, "a heap-only string is requested exactly once");
        stateConvertResultFree(&r);

        wa.strings = (StateStrings){&asked, recordedAt, NULL};
        ok = stateConvert(&wa, &wb, 1, &r, err, sizeof err);
        check(ok && r.size == t.n && get64(r.body + heapOff + 32) == 0x2000 + SHIFT,
              "the recorded string alone relocates the heap pointer");
        check(ok && r.size == t.n && get64(r.body + heapOff + 24) == 0, "the null heap pointer stays null");
        stateConvertResultFree(&r);
        free(a.p);
        free(t.p);
    }

    /* Cut the final chunk's payload by one byte. */
    {
        Bytes a = {0};
        stateBody(&a, 0, 5);
        Asked asked = {.inner = stateRoStrings(stra)};
        StateConvertSide wa = {a.p, a.n - 1, sa, {&asked, askedAt, NULL}};
        StateConvertResult r;
        memset(&r, 0xAA, sizeof r);
        int ok = stateConvertEncode(&wa, &r, err, sizeof err);
        check(ok == 0, "the encoding refuses a truncated writer body");
        check(strcmp(err, "a damaged state body") == 0, "the encoding reports a damaged state body");
        check(r.body == NULL && r.size == 0 && r.safePoint == 0, "the encoding clears the body and safe point");
        check(r.encodeWarnings == NULL && r.encodeWarningCount == 0, "the encoding clears the encode warnings");
        check(r.decodeWarnings == NULL && r.decodeWarningCount == 0, "the encoding clears the decode warnings");
        check(r.ruleNotes == NULL && r.ruleNoteCount == 0, "the encoding clears the rule notes");
        check(asked.count == 0, "the encoding asks for no strings from a truncated writer body");
        free(a.p);
    }

    /* a template of another moment: its raw chunk at the writer's size, the others as they are */
    {
        Bytes a = {0}, t = {0}, want = {0};
        stateBody(&a, 0, 5);
        stateBody(&t, 1, 0);
        uint8_t* tp = NULL;
        size_t tn = 0;
        int ok = stateConvertTemplate(t.p, t.n, sb, a.p, a.n, &tp, &tn, err, sizeof err);
        check(ok && tn == t.n - 2 && tp[0] == 6 && memcmp(tp + 1, "zz.raw", 6) == 0 && tp[7] == 3 &&
                  memcmp(tp + 11, "\0\0\0", 3) == 0 && memcmp(tp + 14, t.p + 16, t.n - 16) == 0,
              "a template of another moment: the raw chunk at the writer's size, zeros; the others as they are");
        StateConvertSide wa = {a.p, a.n, sa, stateRoStrings(stra)};
        StateConvertSide wb = {tp, tn, sb, stateRoStrings(strb)};
        StateConvertResult r;
        expectedBody(&want, 1);
        ok = ok && stateConvert(&wa, &wb, 1, &r, err, sizeof err);
        /* the expected body with the raw chunk as the writer has it: "abc" */
        check(ok && r.size == want.n - 2 && memcmp(r.body, "\x06zz.raw\x03\0\0\0abc", 14) == 0 &&
                  memcmp(r.body + 14, want.p + 16, want.n - 16) == 0,
              "converted through it: the writer's raw bytes whole");
        if (ok) stateConvertResultFree(&r);
        free(tp);

        /* The clean boot used to leave a Debug menu run predates sign-in.
         * The converted body must carry the slot's exact hit counters. */
        const uint8_t progress[] = {9, 8, 7};
        uint64_t noCopy = 0;
        size_t tail = a.n;
        chunk(&a, "achievements.progress", progress, sizeof progress);
        chunk(&a, "storyend.copySize", &noCopy, sizeof noCopy);
        chunk(&t, "storyend.copySize", &noCopy, sizeof noCopy);
        ok = stateConvertTemplate(t.p, t.n, sb, a.p, a.n, &tp, &tn, err, sizeof err);
        wa = (StateConvertSide){a.p, a.n, sa, stateRoStrings(stra)};
        wb = (StateConvertSide){tp, tn, sb, stateRoStrings(strb)};
        ok = ok && stateConvert(&wa, &wb, 1, &r, err, sizeof err);
        check(ok && r.size == want.n - 2 + a.n - tail && !memcmp(r.body + want.n - 2, a.p + tail, a.n - tail),
              "conversion from boot keeps the saved progress ahead of story completion");
        if (ok) stateConvertResultFree(&r);
        free(tp);
        free(a.p);
        free(t.p);
        free(want.p);
    }

    /* Memory and a chunk filled by its schema type keep the reader's bytes across moment changes. */
    {
        Bytes reader = {0}, writer = {0}, want = {0};
        const uint8_t memory[] = {1, 2, 3, 4, 5, 6};
        const uint8_t thing[] = {7, 8, 9, 10}; /* hw.thing is a four-byte s32 in sb */
        const uint8_t raw[] = {11, 12};
        const uint8_t writerData[] = {13, 14, 15, 16, 17};
        const uint8_t zeros[5] = {0};
        chunk(&reader, "mem.main.data", memory, sizeof memory);
        chunk(&reader, "hw.thing", thing, sizeof thing);
        chunk(&reader, "zz.raw", raw, sizeof raw);
        chunk(&writer, "zz.raw", writerData, 5);
        chunk(&writer, "hw.thing", writerData, 3);
        chunk(&writer, "mem.main.data", writerData, 2);
        chunk(&want, "mem.main.data", memory, sizeof memory);
        chunk(&want, "hw.thing", thing, sizeof thing);
        chunk(&want, "zz.raw", zeros, 5);

        uint8_t* tp = NULL;
        size_t tn = 0;
        int ok = stateConvertTemplate(reader.p, reader.n, sb, writer.p, writer.n, &tp, &tn, err, sizeof err);
        check(ok == 1, "adjust a template with memory, typed and raw chunks of different sizes");
        check(ok == 1 && tn == want.n && memcmp(tp, want.p, want.n) == 0,
              "adjusted template keeps reader order and memory and typed sizes and bytes, and zero-fills resized raw");
        free(tp);

        /* The same tag is resized when its reader payload does not fill the schema type. */
        reader.n = want.n = 0;
        chunk(&reader, "hw.thing", thing, sizeof thing - 2);
        chunk(&want, "hw.thing", zeros, 3);
        ok = stateConvertTemplate(reader.p, reader.n, sb, writer.p, writer.n, &tp, &tn, err, sizeof err);
        check(ok == 1 && tn == want.n && memcmp(tp, want.p, want.n) == 0,
              "hw.thing with a reader size different from its type is resized and zero-filled");
        free(tp);
        free(reader.p);
        free(writer.p);
        free(want.p);
    }

    /* A story copy in the running game must not add chunks to an older
     * state. For a new state, the saved moment decides the copy's size. */
    {
        Bytes live = {0}, old = {0}, empty = {0};
        uint64_t fullSize = 4, noCopy = 0;
        const uint8_t raw[] = {1, 2, 3, 4};
        chunk(&old, "zz.raw", raw, sizeof raw);
        chunk(&live, "zz.raw", raw, sizeof raw);
        chunk(&live, "storyend.copySize", &fullSize, sizeof fullSize);
        chunk(&live, "storyend.bytes", raw, sizeof raw);
        chunk(&empty, "zz.raw", raw, sizeof raw);
        chunk(&empty, "storyend.copySize", &noCopy, sizeof noCopy);
        chunk(&empty, "storyend.bytes", raw, 0);
        uint8_t* tp = NULL;
        size_t tn = 0;
        int ok = stateConvertTemplate(live.p, live.n, sb, old.p, old.n, &tp, &tn, err, sizeof err);
        check(ok && tn == old.n && !memcmp(tp, old.p, tn), "no story chunks in an older state's template");
        free(tp);
        ok = stateConvertTemplate(live.p, live.n, sb, empty.p, empty.n, &tp, &tn, err, sizeof err);
        check(ok && tn == empty.n, "no story copy in a state saved before the last battles");
        free(tp);
        ok = stateConvertTemplate(empty.p, empty.n, sb, live.p, live.n, &tp, &tn, err, sizeof err);
        check(ok && tn == live.n, "room for the saved story copy even when there is none now");
        free(tp);
        free(old.p);
        free(live.p);
        free(empty.p);
    }

    /* Optional trailing gametextlines part: omitted when converting an older state without it,
     * and sized from the saved state even when the live game currently holds no entries. */
    {
        Bytes live = {0}, old = {0}, empty = {0};
        uint64_t one = 1, none = 0;
        const uint8_t raw[32] = {1, 2, 3, 4};
        chunk(&old, "zz.raw", raw, 4);
        chunk(&live, "zz.raw", raw, 4);
        chunk(&live, "gametextlines.lineCount", &one, sizeof one);
        chunk(&live, "gametextlines.entries", raw, sizeof raw);
        chunk(&empty, "zz.raw", raw, 4);
        chunk(&empty, "gametextlines.lineCount", &none, sizeof none);
        chunk(&empty, "gametextlines.entries", raw, 0);
        uint8_t* tp = NULL;
        size_t tn = 0;
        int ok = stateConvertTemplate(live.p, live.n, sb, old.p, old.n, &tp, &tn, err, sizeof err);
        check(ok && tn == old.n && !memcmp(tp, old.p, tn), "no gametextlines chunks in an older state's template");
        free(tp);
        ok = stateConvertTemplate(empty.p, empty.n, sb, live.p, live.n, &tp, &tn, err, sizeof err);
        check(ok && tn == live.n, "room for saved gametextlines even when the live game has none");
        free(tp);
        free(old.p);
        free(live.p);
        free(empty.p);
    }

    /* Optional trailing vramstamps part: omitted when converting an older state without it,
     * and sized from the saved state even when the live game currently holds no runs. */
    {
        Bytes live = {0}, old = {0}, empty = {0};
        uint32_t clk = 42;
        uint64_t one = 2, none = 0;
        const uint8_t raw[16] = {1, 2, 3, 4};
        chunk(&old, "zz.raw", raw, 4);
        chunk(&live, "zz.raw", raw, 4);
        chunk(&live, "vramstamps.clock", &clk, sizeof clk);
        chunk(&live, "vramstamps.runCount", &one, sizeof one);
        chunk(&live, "vramstamps.runs", raw, sizeof raw);
        chunk(&empty, "zz.raw", raw, 4);
        chunk(&empty, "vramstamps.clock", &clk, sizeof clk);
        chunk(&empty, "vramstamps.runCount", &none, sizeof none);
        chunk(&empty, "vramstamps.runs", raw, 0);
        uint8_t* tp = NULL;
        size_t tn = 0;
        int ok = stateConvertTemplate(live.p, live.n, sb, old.p, old.n, &tp, &tn, err, sizeof err);
        check(ok && tn == old.n && !memcmp(tp, old.p, tn), "no vramstamps chunks in an older state's template");
        free(tp);
        ok = stateConvertTemplate(empty.p, empty.n, sb, live.p, live.n, &tp, &tn, err, sizeof err);
        check(ok && tn == live.n, "room for saved vramstamps even when the live game has none");
        free(tp);
        free(old.p);
        free(live.p);
        free(empty.p);
    }

    /* Optional achievements.progress chunk: omitted when converting an older state without it,
     * and carried raw at the writer's size when both states include it. */
    {
        Bytes reader = {0}, writer = {0}, want = {0};
        const uint8_t raw[] = {11, 12};
        const uint8_t liveProg[] = {1, 2, 3, 4, 5, 6};
        const uint8_t savedProg[] = {9, 8, 7};
        chunk(&reader, "zz.raw", raw, sizeof raw);
        chunk(&reader, "achievements.progress", liveProg, sizeof liveProg);
        chunk(&writer, "zz.raw", raw, sizeof raw);
        chunk(&want, "zz.raw", raw, sizeof raw);

        uint8_t* tp = NULL;
        size_t tn = 0;
        int ok = stateConvertTemplate(reader.p, reader.n, sb, writer.p, writer.n, &tp, &tn, err, sizeof err);
        check(ok == 1 && tn == want.n && memcmp(tp, want.p, want.n) == 0,
              "older state without achievements.progress omits the optional chunk from the template");
        free(tp);

        chunk(&writer, "achievements.progress", savedProg, sizeof savedProg);
        uint8_t zeros3[3] = {0};
        chunk(&want, "achievements.progress", zeros3, sizeof zeros3);
        ok = stateConvertTemplate(reader.p, reader.n, sb, writer.p, writer.n, &tp, &tn, err, sizeof err);
        check(ok == 1 && tn == want.n && memcmp(tp, want.p, want.n) == 0,
              "state with achievements.progress keeps the optional chunk at the writer's size");
        free(tp);
        free(reader.p);
        free(writer.p);
        free(want.p);
    }

    {
        Bytes reader = {0}, writer = {0};
        const uint8_t raw[] = {1, 2, 3};
        chunk(&reader, "zz.raw", raw, sizeof raw);
        chunk(&writer, "zz.raw", raw, sizeof raw);
        chunk(&writer, "zz.extra", raw, sizeof raw);

        uint8_t* tp = NULL;
        size_t tn = 0;
        int ok = stateConvertTemplate(reader.p, reader.n, sb, writer.p, writer.n, &tp, &tn, err, sizeof err);
        check(ok == 1 && tp != NULL, "build a template with an intact reader and writer");
        free(tp);

        uint8_t sentinel;
        tp = &sentinel;
        tn = 1;
        err[0] = '\0';
        /* Cut one byte from the final payload, leaving both headers and the first chunk intact. */
        ok = stateConvertTemplate(reader.p, reader.n, sb, writer.p, writer.n - 1, &tp, &tn, err, sizeof err);
        check(ok == 0, "reject a template with a truncated writer payload");
        check(strcmp(err, "a damaged state body") == 0, "report a damaged state body for the truncated writer");
        check(tp == NULL && tn == 0, "clear the template pointer and size when the writer is truncated");
        if (tp != &sentinel) free(tp);
        free(reader.p);
        free(writer.p);
    }

    /* a writer whose queue points at a zero-sized struct: the chunk is carried raw */
    {
        char* tq = schemaText(0, 0);
        char* to = strstr(tq, "\"to\": \"90\"");
        if (to) memcpy(to + 7, "36", 2); /* a pointer to the zero-sized HwEventArg */
        StateSchema* sq = to ? stateSchemaParse(tq, strlen(tq), err, sizeof err) : NULL;
        free(tq);
        Bytes a = {0}, t = {0};
        uint8_t payload[16] = {3}, template[16] = {0}; /* one reader element, larger than the 8-byte pointer */
        put64(payload + 8, 0x1000);
        chunk(&a, "hw.queue", payload, sizeof payload);
        chunk(&t, "hw.queue", template, sizeof template);
        StateConvertSide wa = {a.p, a.n, sq, stateRoStrings(stra)};
        StateConvertSide wb = {t.p, t.n, sb, stateRoStrings(strb)};
        StateConvertResult r;
        int ok = sq && stateConvert(&wa, &wb, 0, &r, err, sizeof err);
        put64(a.p + a.n - 8, 0); /* A's address there: nothing of B's, whose element holds a pointer (the guard) */
        check(ok && r.size == a.n && memcmp(r.body, a.p, a.n) == 0,
              "a pointed-at array with zero-sized writer elements: the raw chunk, without the writer's address");
        check(ok && warningCount(r.decodeWarnings, r.decodeWarningCount, "pointer to nothing known (not carried)") == 1,
              "the writer's address taken out is counted");
        if (ok) stateConvertResultFree(&r);
        free(a.p);
        free(t.p);
        stateSchemaFree(sq);
    }

    /* a reader whose queue points at no struct: the array left empty, warned */
    {
        char* tq = schemaText(SHIFT, 1);
        char* to = strstr(tq, "\"to\": \"91\"");
        if (to) memcpy(to + 7, "20", 2); /* a pointer to s32 */
        StateSchema* sq = to ? stateSchemaParse(tq, strlen(tq), err, sizeof err) : NULL;
        free(tq);
        Bytes a = {0}, t = {0}, want = {0};
        stateBody(&a, 0, 5);
        stateBody(&t, 1, 0);
        expectedBody(&want, 1);
        StateConvertSide wa = {a.p, a.n, sa, stateRoStrings(stra)};
        StateConvertSide wb = {t.p, t.n, sq, stateRoStrings(strb)};
        StateConvertResult r;
        int ok = sq && stateConvert(&wa, &wb, 1, &r, err, sizeof err);
        check(ok && r.size == want.n - 32 && memcmp(r.body, want.p, want.n - 36) == 0 && /* (up to its size: 0) */
                  memcmp(r.body + r.size - 4, "\0\0\0\0", 4) == 0 &&
                  warningCount(r.decodeWarnings, r.decodeWarningCount,
                               "array part not a struct pointer in this build (left empty)") == 1,
              "a pointed-at array the reader's variable types otherwise: left empty, warned");
        if (ok) stateConvertResultFree(&r);
        free(a.p);
        free(t.p);
        free(want.p);
        stateSchemaFree(sq);
    }

    /* the event queue's argument (hw.c: a pointer to struct HwEventArg, never defined) holds an address or a
     * plain number; a conversion carries the number as it is (xg-89ft.80), from a writer whose schema has a
     * plain pointer there (every release before it) too; a reader whose schema has a plain pointer drops it, as
     * any pointer to nothing known (xg-89ft.6) */
    for (int marked = 0; marked <= 1; marked++) {
        static const char argField[] = "{\"name\": \"arg\", \"off\": 8, \"type\": \"";
        char* tn = schemaText(SHIFT, 1);
        char* field = strstr(tn, argField);
        if (field && marked) memcpy(field + strlen(argField), "35", 2);
        StateSchema* sn = field ? stateSchemaParse(tn, strlen(tn), err, sizeof err) : NULL;
        free(tn);
        Bytes a = {0}, t = {0}, want = {0};
        queueNumber = 0x27d;
        stateBody(&a, 0, 5);
        stateBody(&t, 1, 0);
        queueNumber = marked ? 0x27d : 0;
        expectedBody(&want, 1);
        queueNumber = 0;
        StateConvertSide wa = {a.p, a.n, sa, stateRoStrings(stra)};
        StateConvertSide wb = {t.p, t.n, sn, stateRoStrings(strb)};
        StateConvertResult r;
        int ok = sn && stateConvert(&wa, &wb, 1, &r, err, sizeof err);
        check(ok && r.size == want.n && memcmp(r.body, want.p, want.n) == 0 &&
                  warningCount(r.decodeWarnings, r.decodeWarningCount, "pointer to nothing known (not carried)") ==
                      (marked ? 1 : 2),
              marked ? "a number in the event queue's argument (a pointer to HwEventArg): carried as it is"
                     : "a number in a plain pointer of the queue: not carried");
        if (ok) stateConvertResultFree(&r);
        free(a.p);
        free(t.p);
        free(want.p);
        stateSchemaFree(sn);
    }

    /* pointers from a state from elsewhere (xg-89ft.6): a function pointer reaches only a function of the
     * signature its type declares where the reader's schema records signatures (xg-89ft.63: stateSchemaSigFits,
     * the same return type where the pointer's type has no prototype); a data pointer never a function */
    static const struct {
        const char *field, *fn; /* the reader's signatures: the pointer's type's, func_a's */
        int format;             /* its "signatures" (0: none, a schema from before them) */
        int carried;
        const char* what;
    } sigCases[] = {
        {"v(ps:Pair;)", "v(ps:Pair;)", 1, 1, "a function pointer to a function of its signature: carried"},
        {"v(ps:Pair;)", "i4(pv)", 1, 1, "a function of another pointer, its return ignored: carried (the game's casts)"},
        {"v(ps:Pair;,i4)", "v()", 1, 1, "a function of fewer parameters: carried (the game's tables of one type)"},
        {"v(ps:Pair;)", "v(i4)", 1, 0, "a function taking an integer where the pointer passes an address: not carried"},
        {"v(ps:Pair;)", "v(ps:Pair;,i4)", 1, 0, "a function of more parameters than the pointer passes: not carried"},
        {"pv(ps:Pair;)", "i4(ps:Pair;)", 1, 0, "a function returning an integer where an address is read: not carried"},
        {"v(?)", "v(i4,pi1)", 1, 1, "a function pointer without a prototype to a function of its return: carried"},
        {"pv(?)", "i4(i4)", 1, 0, "a function pointer without a prototype to another kind of return: not carried"},
        {"v(ps:Pair;)", NULL, 1, 0, "a function pointer to a function with no signature (a compiler's copy): not carried"},
        {"v(ps:Pair;)", "v(i4)", 0, 1, "a schema from before signatures: function pointers not checked by them"},
        {"v(ps:Pair;)", "v(i4)", 2, 1, "a schema of another signature format: function pointers not checked by them"},
    };
    for (size_t k = 0; k < sizeof sigCases / sizeof sigCases[0]; k++) {
        int same = sigCases[k].carried;
        char* ts = schemaText(SHIFT, 1);
        char* fnType = strstr(ts, "\"fn\": true}");
        char* fnRec = strstr(ts, "\"retail\": 2147614720}");
        size_t n = strlen(ts);
        char* with = malloc(n + 256);
        if (fnType && fnRec && fnType < fnRec) {
            size_t a1 = (size_t)(fnType - ts) + strlen("\"fn\": true"), a2 = (size_t)(fnRec - ts) + strlen("\"retail\": 2147614720");
            char format[48] = "", fnSig[64] = "";
            if (sigCases[k].format) snprintf(format, sizeof format, "\"signatures\": %d, ", sigCases[k].format);
            if (sigCases[k].fn) snprintf(fnSig, sizeof fnSig, ", \"sig\": \"%s\"", sigCases[k].fn);
            snprintf(with, n + 256, "{%s%.*s, \"sig\": \"%s\"%.*s%s%s", format, (int)a1 - 1, ts + 1, sigCases[k].field,
                     (int)(a2 - a1), ts + a1, fnSig, ts + a2);
        }
        StateSchema* ss = fnType && fnRec ? stateSchemaParse(with, strlen(with), err, sizeof err) : NULL;
        free(ts);
        free(with);
        Bytes a = {0}, t = {0};
        stateBody(&a, 0, 5);
        if (a.n > 18 + 16 && a.p[0] == 13 && memcmp(a.p + 1, "mem.main.data", 13) == 0) {
            put64(a.p + 18 + 8, 0x400000); /* ptr (an s32*): func_a */
        }
        stateBody(&t, 1, 0);
        StateConvertSide wa = {a.p, a.n, sa, stateRoStrings(stra)};
        StateConvertSide wb = {t.p, t.n, ss, stateRoStrings(strb)};
        StateConvertResult r;
        int ok = ss && stateConvert(&wa, &wb, 1, &r, err, sizeof err);
        const uint8_t* data = NULL;
        for (size_t i = 0; ok && i + 14 <= r.size; i++) {
            if (r.body[i] == 13 && memcmp(r.body + i + 1, "mem.main.data", 13) == 0) {
                data = r.body + i + 1 + 13 + 4;
                break;
            }
        }
        uint64_t fn = 0, ptr = 0;
        for (int i = 7; data && i >= 0; i--) {
            fn = fn << 8 | data[32 + i];
            ptr = ptr << 8 | data[8 + i];
        }
        check(ok && data && fn == (same ? 0x400000 + SHIFT : 0) &&
                  warningCount(r.decodeWarnings, r.decodeWarningCount,
                               "function pointer to a function of another type (not carried)") == (same ? 0 : 1),
              sigCases[k].what);
        check(ok && data && ptr == 0 &&
                  warningCount(r.decodeWarnings, r.decodeWarningCount, "data pointer to a function (not carried)") == 1,
              "a data pointer to a function: not carried, warned");
        if (ok) stateConvertResultFree(&r);
        free(a.p);
        free(t.p);
        stateSchemaFree(ss);
    }

    /* a stackless state must be at a safe point */
    Bytes a = {0}, t = {0};
    stateBody(&a, 0, 0);
    stateBody(&t, 1, 0);
    StateConvertSide wa = {a.p, a.n, sa, stateRoStrings(stra)};
    StateConvertSide wb = {t.p, t.n, sb, stateRoStrings(strb)};
    StateConvertResult r;
    check(!stateConvert(&wa, &wb, 1, &r, err, sizeof err) && strstr(err, "safe point"),
          "a stackless conversion of a state not at a safe point is refused");
    wa.size = a.n - 2; /* the last chunk runs past the body's end */
    check(!stateConvert(&wa, &wb, 0, &r, err, sizeof err) && strstr(err, "damaged"), "a damaged body is refused");
    stateConvertResultFree(&r);

    wa.size = a.n;
    int intact = stateConvert(&wa, &wb, 0, &r, err, sizeof err);
    check(intact, "conversion succeeds with both bodies intact");
    stateConvertResultFree(&r);
    if (intact) heapMetadataChecks(wa, wb);
    wb.size = t.n - 2; /* the last reader chunk runs past the template's end */
    check(stateConvert(&wa, &wb, 0, &r, err, sizeof err) == 0, "a truncated reader template is refused");
    check(strstr(err, "damaged") != NULL, "a truncated reader template is reported as damaged");
    check(r.body == NULL && r.size == 0, "a truncated reader template leaves no converted body");
    stateConvertResultFree(&r);
    free(a.p);
    free(t.p);
    stateRoStringsFree(stra);
    stateRoStringsFree(strb);
    stateSchemaFree(sa);
    stateSchemaFree(sb);
}

/* ---- the state rules (docs/CANONICAL_STATES.md 17.2): one layout before and after a set of changes ---- */

static uint32_t nameHash(const char* s) { /* pcStateTypeId */
    uint32_t h = 0x811C9DC5u;
    for (; *s; s++) {
        if (*s != ' ') h = (h ^ (uint8_t)*s) * 0x01000193u;
    }
    return h ? h : 1;
}

/* Before (revision 1, no rules) or after (revision 2, a rule for each change): a struct's member renamed
 * (pcOld -> pcNew), one whose values changed meaning (0 1 2 -> 5 7 9), one removed (pcGone: 4 before it), one
 * reset (pcMood), one added with a default (pcLevel: 3); a variable renamed; a function renamed; a game member
 * retyped (u8[4] -> s32: its PS1 bytes); a heap type renamed (its blocks' type hash too); a host part's tag
 * renamed; and a rule of a kind no converter knows yet. */
static char* rulesSchema(int after, const char* customRules) {
    const char* keep = after
        ? "{\"name\": \"pcNew\", \"off\": 0, \"type\": \"20\", \"retail\": null}, {\"name\": \"pcMode\", \"off\": 4, \"type\": \"20\", \"retail\": null},"
          " {\"name\": \"pcMood\", \"off\": 8, \"type\": \"20\", \"retail\": null}, {\"name\": \"pcLevel\", \"off\": 12, \"type\": \"20\", \"retail\": null}"
        : "{\"name\": \"pcOld\", \"off\": 0, \"type\": \"20\", \"retail\": null}, {\"name\": \"pcMode\", \"off\": 4, \"type\": \"20\", \"retail\": null},"
          " {\"name\": \"pcGone\", \"off\": 8, \"type\": \"20\", \"retail\": null}, {\"name\": \"pcMood\", \"off\": 12, \"type\": \"20\", \"retail\": null}";
    const char* game = after ? "{\"name\": \"m0_a\", \"off\": 0, \"type\": \"20\", \"retail\": 0}"
                             : "{\"name\": \"m0\", \"off\": 0, \"type\": \"62\", \"retail\": 0}";
    const char* thing = after ? "NewThing" : "OldThing";
    const char* var = after ? "pcNewVar" : "pcOldVar";
    const char* fn = after ? "tickNew" : "tickOld";
    const char* tag = after ? "newTag" : "oldTag";
    const char* rules = after
        ? "{\"language\": 1, \"revision\": 2, \"list\": ["
          " {\"kind\": \"was\", \"rev\": 2, \"type\": \"Keep\", \"member\": \"pcNew\", \"tids\": [\"10\"], \"field\": \"pc:pcNew\", \"old\": \"pc:pcOld\"},"
          " {\"kind\": \"values\", \"rev\": 2, \"type\": \"Keep\", \"tids\": [\"10\"], \"field\": \"pc:pcMode\", \"map\": [[0, 5], [1, 7], [2, 9]]},"
          " {\"kind\": \"removed\", \"rev\": 2, \"type\": \"Keep\", \"tids\": [\"10\"], \"fields\": [\"pc:pcGone\"], \"value\": 4},"
          " {\"kind\": \"reset\", \"rev\": 2, \"type\": \"Keep\", \"tids\": [\"10\"], \"field\": \"pc:pcMood\"},"
          " {\"kind\": \"default\", \"type\": \"Keep\", \"tids\": [\"10\"], \"field\": \"pc:pcLevel\", \"value\": 3},"
          " {\"kind\": \"was\", \"rev\": 2, \"var\": \"main:pc:pcNewVar\", \"old\": \"main:pc:pcOldVar\"},"
          " {\"kind\": \"was\", \"rev\": 2, \"fn\": \"tickNew\", \"old\": \"tickOld\"},"
          " {\"kind\": \"was\", \"rev\": 2, \"typename\": \"NewThing\", \"old\": \"OldThing\"},"
          " {\"kind\": \"was\", \"rev\": 2, \"tag\": \"hw.newTag\", \"old\": \"hw.oldTag\"},"
          " {\"kind\": \"values\", \"rev\": 2, \"var\": \"main:pc:pcModeVar\", \"map\": [[0, 5], [1, 7]]},"
          " {\"kind\": \"reset\", \"rev\": 2, \"var\": \"main:pc:pcReset\"},"
          " {\"kind\": \"default\", \"var\": \"main:pc:pcAdded\", \"value\": 12},"
          " {\"kind\": \"removed\", \"rev\": 2, \"vars\": [\"main:pc:pcDropped\"], \"value\": 21},"
          " {\"kind\": \"someday\", \"rev\": 2, \"var\": \"main:pc:pcNewVar\"}]}"
        : "{\"language\": 1, \"revision\": 1, \"list\": []}";
    if (customRules) rules = customRules;
    size_t size = 16384 + strlen(rules);
    char* out = malloc(size);
    snprintf(out, size,
        "{\"version\": \"us\", \"exe\": \"\","
        " \"types\": {\"10\": {\"k\": \"struct\", \"size\": 16, \"name\": \"Keep\", \"owner\": \"port\", \"fields\": [%s]},"
        "  \"11\": {\"k\": \"struct\", \"size\": 8, \"name\": \"Game\", \"owner\": \"game\", \"fields\": [%s,"
        "    {\"name\": \"m4_b\", \"off\": 4, \"type\": \"20\", \"retail\": 4}]},"
        "  \"12\": {\"k\": \"struct\", \"size\": 16, \"name\": \"%s\", \"owner\": \"port\", \"fields\": ["
        "    {\"name\": \"m0_a\", \"off\": 0, \"type\": \"20\", \"retail\": 0}, {\"name\": \"m8_self\", \"off\": 8, \"type\": \"31\", \"retail\": 8}]},"
        "  \"20\": {\"k\": \"int\", \"size\": 4, \"signed\": true, \"name\": \"s32\"},"
        "  \"60\": {\"k\": \"int\", \"size\": 1, \"signed\": false, \"name\": \"u8\"},"
        "  \"62\": {\"k\": \"arr\", \"of\": \"60\", \"n\": 4, \"size\": 4},"
        "  \"31\": {\"k\": \"ptr\", \"size\": 8, \"fn\": false, \"to\": \"12\"},"
        "  \"40\": {\"k\": \"ptr\", \"size\": 8, \"fn\": true},"
        "  \"80\": {\"k\": \"ptr\", \"size\": 8, \"fn\": false}},"
        " \"type_names\": {\"Keep\": \"10\", \"Game\": \"11\", \"%s\": \"12\"},"
        " \"variables\": ["
        "  {\"name\": \"keep\", \"addr\": 4096, \"size\": 16, \"module\": \"main\", \"section\": \"data\", \"retail\": null, \"platform\": null, \"tid\": \"10\"},"
        "  {\"name\": \"%s\", \"addr\": 4112, \"size\": 4, \"module\": \"main\", \"section\": \"data\", \"retail\": null, \"platform\": null, \"tid\": \"20\"},"
        "  {\"name\": \"pcFn\", \"addr\": 4120, \"size\": 8, \"module\": \"main\", \"section\": \"data\", \"retail\": null, \"platform\": null, \"tid\": \"40\"},"
        "  {\"name\": \"D_80100000\", \"addr\": 4128, \"size\": 8, \"module\": \"main\", \"section\": \"data\", \"retail\": 2148532224, \"platform\": null, \"tid\": \"11\"},"
        "  {\"name\": \"safePointId\", \"addr\": 4136, \"size\": 4, \"module\": \"main\", \"section\": \"data\", \"retail\": null, \"platform\": null, \"tid\": \"20\"},"
        "  {\"name\": \"heapFirstBlockData\", \"addr\": 4144, \"size\": 8, \"module\": \"main\", \"section\": \"data\", \"retail\": null, \"platform\": null, \"tid\": \"80\"},"
        "  {\"name\": \"pcThing\", \"addr\": 4152, \"size\": 8, \"module\": \"main\", \"section\": \"data\", \"retail\": null, \"platform\": null, \"tid\": \"31\"},"
        "  {\"name\": \"pcModeVar\", \"addr\": 4160, \"size\": 4, \"module\": \"main\", \"section\": \"data\", \"retail\": null, \"platform\": null, \"tid\": \"20\"},"
        "  {\"name\": \"pcReset\", \"addr\": 4164, \"size\": 4, \"module\": \"main\", \"section\": \"data\", \"retail\": null, \"platform\": null, \"tid\": \"20\"},"
        "  {\"name\": \"%s\", \"addr\": 4168, \"size\": 4, \"module\": \"main\", \"section\": \"data\", \"retail\": null, \"platform\": null, \"tid\": \"20\"},"
        "  {\"name\": \"%s\", \"addr\": 20480, \"size\": 4, \"module\": null, \"section\": null, \"retail\": null, \"platform\": \"system/hw.c\", \"tid\": \"20\"}],"
        " \"functions\": [{\"name\": \"%s\", \"addr\": 4194304, \"side\": \"port\", \"retail\": null}],"
        " \"symbols\": [[\"%s\", 4194304, 16, \"T\"]], \"ro\": [],"
        " \"sections\": {\"main.data\": [4096, 4352]},"
        " \"regions\": {\"heapArena\": [65536, 65792], \"gameStack\": [131072, 131328], \"pcScratchpad\": [196608, 197632]},"
        " \"parts\": {\"hw\": \"system/hw.c\"},"
        " \"heap_types\": {\"%08x\": {\"name\": \"%s\", \"spec\": {\"tid\": \"12\"}}},"
        " \"counted\": {}, \"unions\": {}, \"rules\": %s}",
        keep, game, thing, thing, var, after ? "pcAdded" : "pcDropped", tag, fn, fn, nameHash(thing), thing, rules);
    return out;
}

/* A state of that layout (its own values): keep, the variable, the function pointer, the game struct, the
 * safe point, the heap with its one block, the host part. */
static void rulesBody(Bytes* b, int after, int mode, int mood, int level) {
    uint8_t data[0x100], heap[0x100] = {0}, part[4] = {0x0D, 0x0C, 0x0B, 0x0A};
    memset(data, 0xEE, sizeof data); /* outside every variable: the reader's own */
    put32(data + 0, 11);
    put32(data + 4, (uint32_t)mode);
    put32(data + 8, after ? (uint32_t)mood : 4);
    put32(data + 12, after ? (uint32_t)level : (uint32_t)mood);
    put32(data + 16, 41);
    put32(data + 20, 0xEEEEEEEE);
    put64(data + 24, 0x400000);
    put32(data + 32, 0x12345678);   /* +0: an s32 after, the u8[4] {78 56 34 12} before: the same bytes */
    put32(data + 36, 9);
    put32(data + 40, 5);            /* safePointId */
    put32(data + 44, 0xEEEEEEEE);
    put64(data + 48, 0x10010);      /* heapFirstBlockData */
    put64(data + 56, 0x10010);      /* pcThing */
    put32(data + 64, after ? 7 : 1); /* pcModeVar: 1 -> 7 */
    put32(data + 68, after ? 8 : 9); /* pcReset */
    put32(data + 72, after ? 12 : 5); /* pcAdded (default 12) after, pcDropped before (21 from a later build) */
    put64(heap + 0, 0x10030);
    put32(heap + 8, 2u << 21);
    put32(heap + 12, nameHash(after ? "NewThing" : "OldThing"));
    put32(heap + 16, 6);
    put64(heap + 24, 0x10010);      /* m8_self */
    put32(heap + 40, 1u << 21);     /* the end */
    chunk(b, "mem.main.data", data, sizeof data);
    chunk(b, "mem.heap", heap, sizeof heap);
    chunk(b, after ? "hw.newTag" : "hw.oldTag", part, 4);
}

static void rulesChecks(void) {
    char err[300];
    char* tb = rulesSchema(0, NULL);
    char* ta = rulesSchema(1, NULL);
    StateSchema* before = stateSchemaParse(tb, strlen(tb), err, sizeof err);
    StateSchema* after = stateSchemaParse(ta, strlen(ta), err, sizeof err);
    free(tb);
    free(ta);
    check(before && after && stateSchemaRevision(after) == 2, "rules: the two layouts' schemas parse");
    if (!before || !after) {
        printf("  %s\n", err);
        stateSchemaFree(before);
        stateSchemaFree(after);
        return;
    }
    StateStrings none = {NULL, NULL, NULL};
    for (int dir = 0; dir < 2; dir++) { /* 0: before's state into after (forward), 1: after's into before (backward) */
        Bytes w = {0}, t = {0};
        rulesBody(&w, dir, dir ? 7 : 1, dir ? 6 : 7, 3);
        rulesBody(&t, !dir, 0, 0, 0);
        StateConvertSide ws = {w.p, w.n, dir ? after : before, none};
        StateConvertSide rs = {t.p, t.n, dir ? before : after, none};
        StateConvertResult r;
        int ok = stateConvert(&ws, &rs, 1, &r, err, sizeof err);
        check(ok, dir ? "rules: backward converts" : "rules: forward converts");
        if (!ok) {
            printf("  %s\n", err);
            free(w.p);
            free(t.p);
            continue;
        }
        /* the reader's chunks: its data at 4 + 13 + 4, its heap after, its part last */
        const uint8_t* d = r.body + 1 + 13 + 4;
        const uint8_t* h = d + 0x100 + 1 + 8 + 4;
        const uint8_t* part = h + 0x100 + 1 + 9 + 4;
        if (!dir) {
            check(get32(d + 0) == 11 && get32(d + 4) == 7 && get32(d + 8) == 0 && get32(d + 12) == 3,
                  "forward: a member renamed, a value mapped (1 -> 7), a reset member not carried, a default given");
        } else {
            check(get32(d + 0) == 11 && get32(d + 4) == 1 && get32(d + 8) == 4 && get32(d + 12) == 0,
                  "backward: by the newer writer's rules: renamed, mapped back (7 -> 1), the removed member's value, reset");
        }
        check(get32(d + 16) == 41 && get64(d + 24) == 0x400000, dir ? "backward: a renamed variable and function"
                                                                     : "forward: a renamed variable and function");
        check(memcmp(d + 32, "\x78\x56\x34\x12", 4) == 0 && get32(d + 36) == 9 && get32(d + 40) == 5,
              "the game member retyped, by its PS1 bytes");
        check(get32(h + 12) == nameHash(dir ? "OldThing" : "NewThing") && get32(h + 16) == 6 && get64(h + 24) == 0x10010,
              "a heap block of a renamed type: its part found, its header's hash the reader's name's");
        check(memcmp(part, "\x0D\x0C\x0B\x0A", 4) == 0, "a host part whose tag was renamed");
        check(get32(d + 64) == (dir ? 1u : 7u) && get32(d + 68) == 0 && get32(d + 72) == (dir ? 21u : 12u),
              dir ? "backward: a variable's value mapped back, a reset one not carried, a removed one its rule's value"
                  : "forward: a variable's value mapped, a reset one not carried, an added one its default");
        check(warningCount(r.decodeWarnings, r.decodeWarningCount, "variable reset by a state rule (not carried)") == 1 &&
                  warningCount(r.decodeWarnings, r.decodeWarningCount,
                               dir ? "variable removed by a later build (given the value its rule names)"
                                   : "variable not in the state (given its default)") == 1,
              "the variables' rules, warned");
        check(warningCount(r.decodeWarnings, r.decodeWarningCount, "state rule this build cannot read (ignored)") == 1,
              "a rule of a kind this converter does not know: ignored, counted, not refused");
        check(warningCount(r.decodeWarnings, r.decodeWarningCount, "field reset by a state rule (not carried)") == 1 &&
                  warningCount(r.ruleNotes, r.ruleNoteCount, "values mapped by a state rule") == 2 &&
                  warningCount(r.ruleNotes, r.ruleNoteCount, "carried by its PS1 bytes") == 1 &&
                  warningCount(r.ruleNotes, r.ruleNoteCount, "type hash remapped by a state rule") == 1 &&
                  warningCount(r.ruleNotes, r.ruleNoteCount, "renamed by a state rule") == 4,
              "what the rules did, counted");
        check(warningCount(r.decodeWarnings, r.decodeWarningCount, dir ? "field removed by a later build (given the value its rule names)"
                                                                        : "field missing in the state (given its default)") == 1,
              dir ? "backward: the removed member, warned" : "forward: the added member, warned");
        stateConvertResultFree(&r);
        free(w.p);
        free(t.p);
    }
    /* the same revision both sides: no history rule, the reader's own default still there */
    Bytes w = {0}, t = {0};
    rulesBody(&w, 1, 7, 6, 3);
    rulesBody(&t, 1, 0, 0, 0);
    StateConvertSide ws = {w.p, w.n, after, none}, rs = {t.p, t.n, after, none};
    StateConvertResult r;
    int ok = stateConvert(&ws, &rs, 1, &r, err, sizeof err);
    check(ok && r.ruleNoteCount == 0 && r.decodeWarningCount == 0 && get32(r.body + 18 + 4) == 7 && get32(r.body + 18 + 8) == 6,
          "the same revision: nothing applies, nothing ignored");
    if (ok) stateConvertResultFree(&r);
    free(w.p);
    free(t.p);
    stateSchemaFree(before);
    stateSchemaFree(after);
}

/* The same layout at every revision. Each mapping needs the previous mapping's result. */
static StateSchema* historySchema(int revision) {
    Bytes rules = {0};
    char text[256], err[300];
    snprintf(text, sizeof text, "{\"language\": 1, \"revision\": %d, \"list\": [", revision);
    bytesAdd(&rules, text, strlen(text));
    for (int i = 1; i <= revision; i++) {
        snprintf(text, sizeof text,
            "%s{\"kind\": \"values\", \"rev\": %d, \"var\": \"main:pc:pcModeVar\", \"map\": [[%d, %d]]},"
            " {\"kind\": \"values\", \"rev\": %d, \"type\": \"Keep\", \"tids\": [\"10\"], \"field\": \"pc:pcMode\", \"map\": [[%d, %d]]}",
            i == 1 ? "" : ",", i, i - 1, i, i, i - 1, i);
        bytesAdd(&rules, text, strlen(text));
    }
    bytesAdd(&rules, "]}", sizeof "]}");
    char* json = rulesSchema(0, (const char*)rules.p);
    free(rules.p);
    StateSchema* schema = stateSchemaParse(json, strlen(json), err, sizeof err);
    free(json);
    check(schema && stateSchemaRevision(schema) == revision, "history schema parses at the requested revision");
    if (!schema) printf("  revision %d: %s\n", revision, err);
    return schema;
}

static void historyChecks(void) {
    StateSchema* before = historySchema(0);
    if (!before) return;
    const size_t data = 1 + strlen("mem.main.data") + 4;
    StateStrings none = {0};
    for (int revision = 64; revision <= 65; revision++) {
        StateSchema* after = historySchema(revision);
        if (!after) continue;
        for (int backward = 0; backward < 2; backward++) {
            int from = backward ? revision : 0, to = backward ? 0 : revision;
            Bytes w = {0}, t = {0};
            rulesBody(&w, 0, from, 0, 0);
            put32(w.p + data + 64, (uint32_t)from); /* pcModeVar starts at the same value as Keep.pcMode */
            rulesBody(&t, 0, -1, 0, 0);
            StateConvertSide ws = {w.p, w.n, backward ? after : before, none};
            StateConvertSide rs = {t.p, t.n, backward ? before : after, none};
            StateConvertResult r;
            char err[300], label[100];
            int ok = stateConvert(&ws, &rs, 1, &r, err, sizeof err);
            check(ok && r.size == t.n, "history converts with the expected body size");
            if (ok && r.size == t.n) {
                const uint8_t* d = r.body + data;
                snprintf(label, sizeof label, "Keep.pcMode history %d -> %d (got %u)", from, to, get32(d + 4));
                check(get32(d + 4) == (uint32_t)to, label);
                snprintf(label, sizeof label, "pcModeVar history %d -> %d (got %u)", from, to, get32(d + 64));
                check(get32(d + 64) == (uint32_t)to, label);
                check(warningCount(r.ruleNotes, r.ruleNoteCount, "values mapped by a state rule") == 2,
                      "history gives one mapping note per target");
            } else {
                printf("  history %d -> %d: %s\n", from, to, err);
            }
            stateConvertResultFree(&r);
            free(w.p);
            free(t.p);
        }
        stateSchemaFree(after);
    }
    stateSchemaFree(before);
}

/* The same PC variable changes from u32[4] to a struct. Only the first member's kind
 * differs between the two readers, so both go through reshape at the same size. */
static void reshapeChecks(void) {
    static const char layout[] =
        "{\"version\": \"us\", \"sections\": {\"main.data\": [0, 16]},"
        " \"variables\": [{\"name\": \"pcValue\", \"addr\": 0, \"size\": 16, \"module\": \"main\","
        "                 \"section\": \"data\", \"retail\": null, \"tid\": \"10\"}],"
        " \"types\": {\"20\": {\"k\": \"int\", \"size\": 4, \"name\": \"u32\"},";
    char json[1024], err[300];
    snprintf(json, sizeof json, "%s \"10\": {\"k\": \"arr\", \"of\": \"20\", \"n\": 4, \"size\": 16}}}", layout);
    StateSchema* writer = stateSchemaParse(json, strlen(json), err, sizeof err);
    check(writer != NULL, "parse the array writer's schema");
    if (!writer) return;

    const uint8_t data[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    uint8_t template[16];
    memset(template, 0xEE, sizeof template);
    Bytes w = {0}, t = {0};
    chunk(&w, "mem.main.data", data, sizeof data);
    chunk(&t, "mem.main.data", template, sizeof template);
    StateStrings none = {0};
    StateConvertSide ws = {w.p, w.n, writer, none};
    for (int plain = 0; plain < 2; plain++) {
        snprintf(json, sizeof json,
            "%s \"30\": {\"k\": \"%s\", \"size\": 8},"
            " \"10\": {\"k\": \"struct\", \"size\": 16, \"name\": \"Settings\", \"owner\": \"port\", \"fields\": ["
            "    {\"name\": \"pcHead\", \"off\": 0, \"type\": \"30\", \"retail\": null},"
            "    {\"name\": \"pcLevel\", \"off\": 8, \"type\": \"20\", \"retail\": null},"
            "    {\"name\": \"pcCount\", \"off\": 12, \"type\": \"20\", \"retail\": null}]}},"
            " \"rules\": {\"language\": 1, \"revision\": 1, \"list\": ["
            "    {\"kind\": \"default\", \"type\": \"Settings\", \"tids\": [\"10\"], \"field\": \"pc:pcLevel\", \"value\": 7}]}}",
            layout, plain ? "int" : "ptr");
        StateSchema* reader = stateSchemaParse(json, strlen(json), err, sizeof err);
        StateConvertSide rs = {t.p, t.n, reader, none};
        StateConvertResult r;
        int ok = reader && stateConvert(&ws, &rs, 0, &r, err, sizeof err);
        check(ok, plain ? "convert the array to a plain struct" : "convert the array to a struct with a pointer");
        if (!ok) {
            printf("  %s\n", err);
        } else {
            const uint8_t* d = r.size == t.n ? r.body + (t.n - sizeof data) : NULL;
            if (plain) {
                check(d && memcmp(d, data, sizeof data) == 0, "a plain struct keeps all 16 bytes despite the default");
                check(r.decodeWarningCount == 0 && r.ruleNoteCount == 1 &&
                          warningCount(r.ruleNotes, r.ruleNoteCount, "value of another type carried as its bytes") == 1,
                      "carrying the array bytes gives one rule note");
            } else {
                check(d && get64(d) == 0, "the array bytes cannot become a pointer");
                check(d && get32(d + 8) == 7, "the reader applies the member's default");
                check(d && get32(d + 12) == 0, "the member without a default stays zero");
                check(r.ruleNoteCount == 0 && r.decodeWarningCount == 1 &&
                          warningCount(r.decodeWarnings, r.decodeWarningCount,
                                       "value of another type in the state (not carried)") == 1,
                      "dropping the array gives one decode warning");
            }
            stateConvertResultFree(&r);
        }
        stateSchemaFree(reader);
    }
    stateSchemaFree(writer);
    free(w.p);
    free(t.p);
}

/* The writer's gap at +4 becomes a variable in the reader. Both layouts leave +8 unused. */
static void bssGapChecks(void) {
    static const char layout[] =
        "{\"version\": \"us\", \"sections\": {\"main.bss\": [0, 12]},"
        " \"types\": {\"20\": {\"k\": \"int\", \"size\": 4, \"name\": \"u32\"}},"
        " \"variables\": [{\"name\": \"shared\", \"addr\": 0, \"size\": 4, \"module\": \"main\","
        "                 \"section\": \"bss\", \"retail\": null, \"tid\": \"20\"}";
    char json[1024], err[300];
    snprintf(json, sizeof json, "%s]}", layout);
    StateSchema* writer = stateSchemaParse(json, strlen(json), err, sizeof err);
    snprintf(json, sizeof json,
        "%s, {\"name\": \"fresh\", \"addr\": 4, \"size\": 4, \"module\": \"main\","
        "     \"section\": \"bss\", \"retail\": null, \"tid\": \"20\"}]}", layout);
    StateSchema* reader = stateSchemaParse(json, strlen(json), err, sizeof err);

    uint8_t bss[12], template[12];
    put32(bss, 0x11223344);
    put32(bss + 4, 0x55667788);
    put32(bss + 8, 0x99AABBCC);
    memset(template, 0xEE, sizeof template);
    Bytes w = {0}, t = {0};
    chunk(&w, "mem.main.bss", bss, sizeof bss);
    chunk(&t, "mem.main.bss", template, sizeof template);
    StateConvertSide ws = {w.p, w.n, writer, {0}}, rs = {t.p, t.n, reader, {0}};
    StateConvertResult r = {0};
    int ok = writer && reader && stateConvert(&ws, &rs, 0, &r, err, sizeof err);
    check(ok && r.size == t.n, "convert a BSS chunk with a new variable in a writer's gap");
    if (!ok) printf("  %s\n", err);
    if (ok && r.size == t.n) {
        const uint8_t* d = r.body + (t.n - sizeof bss);
        check(get32(d) == 0x11223344, "BSS keeps the shared word at +0");
        check(get32(d + 4) == 0, "the new BSS word at +4 starts at zero");
        check(get32(d + 8) == 0x99AABBCC, "BSS keeps the writer's gap at +8");
        check(r.decodeWarningCount == 1 &&
                  warningCount(r.decodeWarnings, r.decodeWarningCount, "variable not in the state (left zero)") == 1,
              "the new BSS word gives one left-zero warning");
    }
    stateConvertResultFree(&r);
    stateSchemaFree(writer);
    stateSchemaFree(reader);
    free(w.p);
    free(t.p);
}

static void repeatedChunkChecks(void) {
    char err[300];
    char* json = schemaText(0, 0);
    StateSchema* schema = stateSchemaParseAt(json, strlen(json), 0, err, sizeof err);
    free(json);
    check(schema != NULL, "parse repeated-chunk schema");
    if (!schema) return;

    Bytes narrow = {0}, wide = {0};
    chunk(&narrow, "wide.wd.arenaUsed", "\0", 1);
    chunk(&narrow, "wide.wd.arenaMem", NULL, 0);
    chunk(&narrow, "wide.wd.arenaUsed", "\0", 1);
    chunk(&narrow, "wide.wd.arenaMem", NULL, 0);
    chunk(&narrow, "wide.wide.columns", "n", 1);
    chunk(&narrow, "hw.thing", "\0\0\0\0", 4);
    chunk(&narrow, "hw.thing", NULL, 0);
    chunk(&wide, "wide.wd.arenaUsed", "\0", 1);
    chunk(&wide, "wide.wd.arenaMem", NULL, 0);
    chunk(&wide, "wide.wd.arenaUsed", "\3", 1);
    chunk(&wide, "wide.wd.arenaMem", "pkt", 3);
    chunk(&wide, "wide.wide.columns", "w", 1);
    chunk(&wide, "wide.wide.target", "first", 5);
    chunk(&wide, "wide.wide.target", "other", 5);
    chunk(&wide, "hw.thing", "\7\0\0\0", 4);
    chunk(&wide, "hw.thing", "buf", 3);

    StateStrings strings = {0};
    for (int i = 0; i < 2; i++) {
        const Bytes* source = i == 0 ? &wide : &narrow;
        const Bytes* live = i == 0 ? &narrow : &wide;
        uint8_t* body = NULL;
        size_t size = 0;
        int ok = stateConvertTemplate(live->p, live->n, schema, source->p, source->n, &body, &size,
                                      err, sizeof err);
        check(ok, "build template with saved number of wide strips");
        if (!ok) continue;
        StateConvertSide writer = {source->p, source->n, schema, strings};
        StateConvertSide reader = {body, size, schema, strings};
        StateConvertResult result;
        ok = stateConvert(&writer, &reader, 0, &result, err, sizeof err);
        check(ok, "convert a state with repeated tags");
        if (ok) {
            check(result.size == source->n && !memcmp(result.body, source->p, source->n),
                  "preserve each repeated chunk, including mixed raw and typed chunks");
            stateConvertResultFree(&result);
        }
        free(body);
    }
    free(narrow.p);
    free(wide.p);
    stateSchemaFree(schema);
}

/* Text and glyph storage: each chunk names a prefix of a differently named variable.
 * Only pointers inside the prefix move with the bytes to the loading game's memory. */
static void textPointerChecks(int glyphs) {
    const char* tag = glyphs ? "gametextfont.glyphs" : "gametext.bytes";
    const char* length = glyphs ? "gametextfont.count" : "gametext.used";
    const char* file = glyphs ? "system/gametext_font.c" : "system/gametext.c";
    enum { TEXTS = 0x9000, SIZE = 64, NO_PART = -1 };
    static const struct {
        int used, at, stays;
        const char* what;
    } rows[] = {
        {40, 0, 1, "a pointer to the first text"},
        {40, 17, 1, "a pointer into a text"},
        {40, 39, 1, "a pointer to the last byte in use"},
        {40, 40, 0, "a pointer behind the bytes in use"},
        {40, SIZE - 1, 0, "a pointer to the texts' last byte, not in use"},
        {40, SIZE, 0, "a pointer behind the texts"},
        {40, -1, 0, "a pointer before the texts"},
        {SIZE, SIZE - 1, 1, "a pointer to the last byte, all in use"},
        {SIZE + 1, 0, 0, "more bytes than there is room for"},
        {0, 0, 0, "no text in use"},
        {NO_PART, 0, 0, "a state without the texts"},
    };
    char* json = insertAfter(schemaText(0, 0), "\"types\": {",
                             "\"texts\": {\"k\": \"arr\", \"of\": \"60\", \"n\": 64, \"size\": 64}, ");
    char vars[512];
    snprintf(vars, sizeof vars,
             "{\"name\": \"before\", \"addr\": 36860, \"size\": 4, \"platform\": \"%s\", \"tid\": \"20\"},"
             "{\"name\": \"%s\", \"addr\": 36864, \"size\": 64, \"platform\": \"%s\", \"tid\": \"texts\"},"
             "{\"name\": \"behind\", \"addr\": 36928, \"size\": 4, \"platform\": \"%s\", \"tid\": \"20\"},",
             file, glyphs ? "glyphSnapshots" : "arenaBytes", file, file);
    if (json) json = insertAfter(json, "\"variables\": [", vars);
    if (json) json = insertAfter(json, "\"parts\": {", glyphs ? "\"gametextfont\": \"system/gametext_font.c\", "
                                                            : "\"gametext\": \"system/gametext.c\", ");
    char err[300] = {0};
    StateSchema* a = json ? stateSchemaParse(json, strlen(json), err, sizeof err) : NULL;
    StateSchema* b = json ? stateSchemaParseAt(json, strlen(json), SHIFT, err, sizeof err) : NULL;
    free(json);
    check(a && b, "the texts' layouts");
    if (!a || !b) printf("  %s\n", err);
    for (size_t i = 0; a && b && i < sizeof rows / sizeof rows[0]; i++) {
        uint8_t data[0x100] = {0}, used[8] = {0}, texts[SIZE + 1];
        for (int k = 0; k < (int)sizeof texts; k++) texts[k] = (uint8_t)(0x40 + k);
        Bytes src = {0}, live = {0}, want = {0};
        chunk(&live, "mem.main.data", data, sizeof data); /* the loading game shows no text yet */
        if (rows[i].used != NO_PART) {
            chunk(&live, length, used, sizeof used);
            chunk(&live, tag, texts, 0);
        }
        put32(data + 48, 5);
        put64(data + 40, (uint64_t)(TEXTS + rows[i].at));
        chunk(&src, "mem.main.data", data, sizeof data);
        put64(data + 40, rows[i].stays ? (uint64_t)(TEXTS + rows[i].at) + SHIFT : 0);
        chunk(&want, "mem.main.data", data, sizeof data);
        if (rows[i].used != NO_PART) {
            put64(used, (uint64_t)rows[i].used);
            for (int k = 0; k < 2; k++) {
                chunk(k ? &want : &src, length, used, sizeof used);
                chunk(k ? &want : &src, tag, texts, (uint32_t)rows[i].used);
            }
        }
        uint8_t* body = NULL;
        size_t size = 0;
        StateConvertResult r = {0};
        int ok = stateConvertTemplate(live.p, live.n, b, src.p, src.n, &body, &size, err, sizeof err);
        if (ok) {
            StateConvertSide wa = {src.p, src.n, a, {0}}, wb = {body, size, b, {0}};
            ok = stateConvert(&wa, &wb, 1, &r, err, sizeof err);
        }
        char what[200];
        snprintf(what, sizeof what, "%s: %s: %s", tag, rows[i].what, rows[i].stays ? "moves with them" : "taken out");
        check(ok && r.size == want.n && !memcmp(r.body, want.p, want.n) &&
                  warningCount(r.decodeWarnings, r.decodeWarningCount, "pointer to what is not the game's (not carried)") ==
                      !rows[i].stays,
              what);
        if (!ok) printf("  %s\n", err);
        stateConvertResultFree(&r);
        free(body);
        free(src.p);
        free(live.p);
        free(want.p);
    }
    stateSchemaFree(a);
    stateSchemaFree(b);
}

/* Platform tables filled identically from the start of every process and handed to the game's windows (pad.c
 * pcPadDialogText's button-picture texts): not saved in a state, carried whenever a pointer falls inside them. */
static void buttonTextPointerChecks(void) {
    enum { STRINGS = 0x9200, SIZE = 192, NO_PART = 0, WITH_PART = 1 };
    static const struct {
        int hasPart, at, stays;
        const char* what;
    } rows[] = {
        {WITH_PART, 0, 1, "a pointer to the first button text"},
        {WITH_PART, 60 * 3, 1, "a pointer to a keyboard button text"},
        {WITH_PART, 60 * 3 + 2, 1, "a pointer to a button text's terminator"},
        {WITH_PART, SIZE - 1, 1, "a pointer to the last byte of the button texts"},
        {WITH_PART, -1, 0, "a pointer before the button texts"},
        {WITH_PART, SIZE, 0, "a pointer behind the button texts"},
        {NO_PART, 0, 0, "a pointer to button texts without the pad part"},
    };
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        char* json = insertAfter(schemaText(0, 0), "\"types\": {",
                                 "\"padrow\": {\"k\": \"arr\", \"of\": \"60\", \"n\": 3, \"size\": 3}, "
                                 "\"padstrings\": {\"k\": \"arr\", \"of\": \"padrow\", \"n\": 64, \"size\": 192}, ");
        if (json) json = insertAfter(json, "\"variables\": [",
                                     "{\"name\": \"before\", \"addr\": 37372, \"size\": 4,"
                                     " \"platform\": \"system/pad.c\", \"tid\": \"20\"},"
                                     "{\"name\": \"strings\", \"addr\": 37376, \"size\": 192,"
                                     " \"platform\": \"system/pad.c\", \"tid\": \"padstrings\"},"
                                     "{\"name\": \"behind\", \"addr\": 37568, \"size\": 4,"
                                     " \"platform\": \"system/pad.c\", \"tid\": \"20\"},");
        if (json && rows[i].hasPart) json = insertAfter(json, "\"parts\": {", "\"pad\": \"system/pad.c\", ");
        char err[300] = {0};
        StateSchema* a = json ? stateSchemaParse(json, strlen(json), err, sizeof err) : NULL;
        StateSchema* b = json ? stateSchemaParseAt(json, strlen(json), SHIFT, err, sizeof err) : NULL;
        free(json);
        check(a && b, "the button texts' layouts");
        if (!a || !b) {
            printf("  %s\n", err);
            stateSchemaFree(a);
            stateSchemaFree(b);
            continue;
        }
        uint8_t data[0x100] = {0};
        Bytes src = {0}, live = {0}, want = {0};
        chunk(&live, "mem.main.data", data, sizeof data);
        put32(data + 48, 5);
        put64(data + 40, (uint64_t)(STRINGS + rows[i].at));
        chunk(&src, "mem.main.data", data, sizeof data);
        put64(data + 40, rows[i].stays ? (uint64_t)(STRINGS + rows[i].at) + SHIFT : 0);
        chunk(&want, "mem.main.data", data, sizeof data);
        uint8_t* body = NULL;
        size_t size = 0;
        StateConvertResult r = {0};
        int ok = stateConvertTemplate(live.p, live.n, b, src.p, src.n, &body, &size, err, sizeof err);
        if (ok) {
            StateConvertSide wa = {src.p, src.n, a, {0}}, wb = {body, size, b, {0}};
            ok = stateConvert(&wa, &wb, 1, &r, err, sizeof err);
        }
        char what[200];
        snprintf(what, sizeof what, "%s: %s", rows[i].what, rows[i].stays ? "moves with them" : "taken out");
        check(ok && r.size == want.n && !memcmp(r.body, want.p, want.n) &&
                  warningCount(r.decodeWarnings, r.decodeWarningCount, "pointer to what is not the game's (not carried)") ==
                      !rows[i].stays,
              what);
        if (!ok) printf("  %s\n", err);
        stateConvertResultFree(&r);
        free(body);
        free(src.p);
        free(live.p);
        free(want.p);
        stateSchemaFree(a);
        stateSchemaFree(b);
    }
}

/* ---- real states ---------------------------------------------------------------------------------- */

static uint8_t* readFile(const char* path, size_t* size) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* p = n >= 0 ? malloc((size_t)n + 1) : NULL;
    if (!p || fread(p, 1, (size_t)n, f) != (size_t)n) {
        free(p);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *size = (size_t)n;
    return p;
}

static uint64_t get64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint64_t)p[i] << (8 * i);
    return v;
}

static uint32_t get32(const uint8_t* p) { return (uint32_t)get64((const uint8_t[8]){p[0], p[1], p[2], p[3]}); }

enum { HEADER_SIZE = 256 };

/* The process's peak resident memory so far in MiB (0 where unknown): the conversion's own is the rise. */
static double peakMiB(void) {
#if defined(__unix__) || defined(__APPLE__)
    struct rusage u;
    if (getrusage(RUSAGE_SELF, &u) == 0) {
#ifdef __APPLE__
        return (double)u.ru_maxrss / (1024.0 * 1024.0);
#else
        return (double)u.ru_maxrss / 1024.0;
#endif
    }
#endif
    return 0;
}

/* statecheck.py read_state: the file and its body unpacked. */
static uint8_t* readState(const char* path, uint8_t** file, size_t* fileSize, size_t* bodySize) {
    *file = readFile(path, fileSize);
    if (!*file || *fileSize < HEADER_SIZE || memcmp(*file, "XGSTATE\0", 8) != 0 || get32(*file + 12) != HEADER_SIZE) {
        fprintf(stderr, "stateconverttest: %s: not a save state\n", path);
        return NULL;
    }
    uint64_t raw = get64(*file + 200), thumb = get32(*file + 216), packed = get64(*file + 224);
    if (HEADER_SIZE + thumb + packed > *fileSize) {
        fprintf(stderr, "stateconverttest: %s: cut short\n", path);
        return NULL;
    }
    uint8_t* body = malloc(raw ? raw : 1);
    if (!body || !stateUnpack(*file + HEADER_SIZE + thumb, packed, body, raw)) {
        fprintf(stderr, "stateconverttest: %s: a damaged body\n", path);
        free(body);
        return NULL;
    }
    if (get32(*file + 180) & STATE_FLAG_WIDE_FULL) {
        raw = stateUnwrapWideBody(body, (size_t)raw);
        if (!raw) {
            fprintf(stderr, "stateconverttest: %s: a damaged wide snapshot\n", path);
            free(body);
            return NULL;
        }
    }
    *bodySize = raw;
    return body;
}

/* The executable's read-only ranges, as statecanon reads them from the file: each range's bytes and the
 * 4096 after it (a string's NUL is searched for that far). */
typedef struct {
    StateRoSegment* seg;
    int32_t count;
    StateRoStrings* strings;
} ExeStrings;

static int exeStrings(const StateSchema* s, ExeStrings* out) {
    const char* exe = stateSchemaExe(s);
    FILE* f = fopen(exe, "rb");
    if (!f) {
        fprintf(stderr, "stateconverttest: cannot open %s (the schema's exe)\n", exe);
        return 0;
    }
    fseek(f, 0, SEEK_END);
    long fileSize = ftell(f);
    out->count = stateSchemaReadOnlyCount(s);
    out->seg = calloc((size_t)out->count + 1, sizeof *out->seg);
    for (int32_t i = 0; i < out->count; i++) {
        uint64_t lo, hi, fo;
        stateSchemaReadOnlyAt(s, i, &lo, &hi, &fo);
        size_t want = (size_t)(hi - lo) + 4096;
        size_t have = fo < (uint64_t)fileSize ? (size_t)((uint64_t)fileSize - fo) : 0;
        size_t n = want < have ? want : have;
        uint8_t* bytes = malloc(n + 1);
        fseek(f, (long)fo, SEEK_SET);
        if (!bytes || fread(bytes, 1, n, f) != n) {
            fclose(f);
            return 0;
        }
        out->seg[i].lo = lo;
        out->seg[i].hi = hi;
        out->seg[i].bytes = bytes;
        out->seg[i].size = n;
    }
    fclose(f);
    out->strings = stateRoStringsNew(out->seg, out->count);
    return out->strings != NULL;
}

static void exeStringsFree(ExeStrings* e) {
    for (int32_t i = 0; i < e->count; i++) free((void*)e->seg[i].bytes);
    free(e->seg);
    stateRoStringsFree(e->strings);
}

static void printWarnings(const char* side, const StateConvertWarning* w, int32_t n) {
    for (int32_t i = 0; i < n; i++) printf("%s %lld %s\n", side, (long long)w[i].count, w[i].text);
}

static Bytes* traceBody;

void stateTestBeforeGuard(const uint8_t* p, size_t size) {
    if (!traceBody) return;
    traceBody->p = malloc(size);
    if (traceBody->p) {
        memcpy(traceBody->p, p, size);
        traceBody->n = size;
    }
}

/* The guard edits in place. Both halves of the trace have exactly the same size. */
static int traceGuard(const char* path, Bytes* body, const StateSchema* schema, int stackless) {
    FILE* f = fopen(path, "wb");
    if (!f || !body->n || fwrite(body->p, 1, body->n, f) != body->n) {
        if (f) fclose(f);
        return 0;
    }
    char err[400];
    StateConvertResult guard;
    int ok = stateConvertGuard(body->p, body->n, schema, stackless, &guard, err, sizeof err);
    if (ok) {
        printWarnings("guard", guard.decodeWarnings, guard.decodeWarningCount);
        ok = fwrite(body->p, 1, body->n, f) == body->n;
    } else {
        fprintf(stderr, "stateconverttest: guard: %s\n", err);
    }
    stateConvertResultFree(&guard);
    return fclose(f) == 0 && ok;
}

static int convertUsage(void) {
    fprintf(stderr, "usage: stateconverttest convert A.xgs SCHEMA_A T.xgs SCHEMA_B OUT.xgs [--stackless] "
                    "[--moment] [--trace-guard FILE]\n");
    return 2;
}

static int convertFiles(int argc, char** argv) {
    if (argc < 7) return convertUsage();
    int stackless = 0, moment = 0;
    const char* trace = NULL;
    Bytes decoded = {0};
    for (int i = 7; i < argc; i++) {
        if (strcmp(argv[i], "--stackless") == 0) {
            stackless = 1;
        } else if (strcmp(argv[i], "--moment") == 0) {
            moment = 1;
        } else if (strcmp(argv[i], "--trace-guard") == 0 && i + 1 < argc && !trace) {
            trace = argv[++i];
        } else {
            fprintf(stderr, "stateconverttest: unknown option %s\n", argv[i]);
            return convertUsage();
        }
    }
    char err[400];
    clock_t t0 = clock();
    uint8_t *fa, *ft;
    size_t na, nt, ba, bt;
    uint8_t* bodyA = readState(argv[2], &fa, &na, &ba);
    uint8_t* bodyT = bodyA ? readState(argv[4], &ft, &nt, &bt) : NULL;
    if (!bodyA || !bodyT) return 1;
    /* each schema at the addresses its state's process had: rebased by the load bias its header records
     * (statecanon state_bias: H_IMAGE, at 232) */
    StateSchema* sa = stateSchemaLoadAt(argv[3], get64(fa + 232), err, sizeof err);
    StateSchema* sb = sa ? stateSchemaLoadAt(argv[5], get64(ft + 232), err, sizeof err) : NULL;
    if (!sa || !sb) {
        fprintf(stderr, "stateconverttest: %s\n", err);
        return 1;
    }
    ExeStrings ea = {0}, eb = {0};
    if (!exeStrings(sa, &ea) || !exeStrings(sb, &eb)) return 1;
    if (moment) {
        uint8_t* adjusted;
        size_t n;
        if (!stateConvertTemplate(bodyT, bt, sb, bodyA, ba, &adjusted, &n, err, sizeof err)) {
            fprintf(stderr, "stateconverttest: %s\n", err);
            return 1;
        }
        free(bodyT);
        bodyT = adjusted;
        bt = n;
    }
    clock_t t1 = clock();
    double before = peakMiB();
    StateConvertSide wa = {bodyA, ba, sa, stateRoStrings(ea.strings)};
    StateConvertSide wb = {bodyT, bt, sb, stateRoStrings(eb.strings)};
    StateConvertResult r;
    traceBody = trace ? &decoded : NULL;
    int converted = stateConvert(&wa, &wb, stackless, &r, err, sizeof err);
    traceBody = NULL;
    if (!converted) {
        free(decoded.p);
        fprintf(stderr, "stateconverttest: %s\n", err);
        return 1;
    }
    clock_t t2 = clock();
    double after = peakMiB();
    /* statecanon write_state: the template's header and thumbnail, the body in stored 1 MiB blocks */
    uint32_t thumb = get32(ft + 216);
    uint8_t head[HEADER_SIZE];
    memcpy(head, ft, HEADER_SIZE);
    put32(head + 180, get32(head + 180) & ~(STATE_FLAG_PORTABLE | STATE_FLAG_WIDE_FULL));
    size_t blocks = 0;
    for (size_t i = 0; i < r.size; i += STATE_PACK_BLOCK) blocks += 8 + (r.size - i < STATE_PACK_BLOCK ? r.size - i : STATE_PACK_BLOCK);
    put64(head + 200, r.size);
    put64(head + 208, stateHash(r.body, r.size, 0));
    put64(head + 224, blocks);
    FILE* f = fopen(argv[6], "wb");
    int ok = f && fwrite(head, 1, HEADER_SIZE, f) == HEADER_SIZE && fwrite(ft + HEADER_SIZE, 1, thumb, f) == thumb;
    for (size_t i = 0; ok && i < r.size; i += STATE_PACK_BLOCK) {
        uint32_t n = (uint32_t)(r.size - i < STATE_PACK_BLOCK ? r.size - i : STATE_PACK_BLOCK);
        uint8_t sizes[8];
        put32(sizes, n);
        put32(sizes + 4, n);
        ok = fwrite(sizes, 1, 8, f) == 8 && fwrite(r.body + i, 1, n, f) == n;
    }
    if (f) ok = fclose(f) == 0 && ok;
    if (!ok) {
        fprintf(stderr, "stateconverttest: cannot write %s\n", argv[6]);
        return 1;
    }
    printf("stateconverttest convert: safe point %lld; wrote %s (%zu bytes); load %.3f s, convert %.3f s; "
           "peak memory %.1f MiB loaded, %.1f MiB after converting\n",
           (long long)r.safePoint, argv[6], r.size, (double)(t1 - t0) / CLOCKS_PER_SEC,
           (double)(t2 - t1) / CLOCKS_PER_SEC, before, after);
    printWarnings("encode", r.encodeWarnings, r.encodeWarningCount);
    printWarnings("decode", r.decodeWarnings, r.decodeWarningCount);
    printWarnings("rule", r.ruleNotes, r.ruleNoteCount);
    if (trace && !traceGuard(trace, &decoded, sb, stackless)) {
        fprintf(stderr, "stateconverttest: cannot trace the guard to %s\n", trace);
        return 1;
    }
    free(decoded.p);
    stateConvertResultFree(&r);
    exeStringsFree(&ea);
    exeStringsFree(&eb);
    free(bodyA);
    free(bodyT);
    free(fa);
    free(ft);
    stateSchemaFree(sa);
    stateSchemaFree(sb);
    return 0;
}

static void convertOptionChecks(void) {
#ifdef _WIN32
#define MISSING_PATH "stateconverttest-missing/"
#else
#define MISSING_PATH "/dev/null/"
#endif
    char* argv[] = {"stateconverttest", "convert", MISSING_PATH "A.xgs", MISSING_PATH "schema-a",
                    MISSING_PATH "T.xgs", MISSING_PATH "schema-b", MISSING_PATH "out.xgs",
                    "--stackles", NULL, NULL};
#undef MISSING_PATH
    int previousFailures = failures;
    int capture[2];
#ifdef _WIN32
    int pipeResult = _pipe(capture, 4096, _O_TEXT);
#else
    int pipeResult = pipe(capture);
#endif
    if (pipeResult < 0) {
        check(0, "create pipe for convert option diagnostics");
        return;
    }
    int stderrFd = fileno(stderr);
    fflush(stderr);
    int savedStderr = dup(stderrFd);
    int redirected = savedStderr >= 0 && dup2(capture[1], stderrFd) >= 0;
    close(capture[1]);
    if (!redirected) {
        check(0, "capture convert option diagnostics");
        if (savedStderr >= 0) close(savedStderr);
        close(capture[0]);
        return;
    }

    int unknown = convertFiles(8, argv);
    fflush(stderr);
    argv[7] = "--stackless";
    argv[8] = "--moment";
    int stacklessFirst = convertFiles(9, argv);
    argv[7] = "--moment";
    argv[8] = "--stackless";
    int momentFirst = convertFiles(9, argv);
    fflush(stderr);
    int restored = dup2(savedStderr, stderrFd) >= 0;
    close(savedStderr);

    FILE* diagnostic = restored ? fdopen(capture[0], "r") : NULL;
    char line[128];
    check(restored, "restore stderr after convert option checks");
    check(diagnostic && fgets(line, sizeof line, diagnostic) &&
              strcmp(line, "stateconverttest: unknown option --stackles\n") == 0,
          "convert diagnostic names unknown option --stackles");
    if (diagnostic) fclose(diagnostic);
    else close(capture[0]);
    check(unknown == 2, "convert rejects --stackles with usage status 2");
    check(stacklessFirst == 1, "convert accepts --stackless --moment and reaches the input error");
    check(momentFirst == 1, "convert accepts --moment --stackless and reaches the input error");
    if (failures == previousFailures) {
        printf("stateconverttest: --stackles named and rejected (status 2); valid options accepted in both orders (status 1)\n");
    }
}

/* Security regressions for converter hardening: negative range counts, negative arena hdr,
 * partial defaults over BSS gaps, selected union tail zeroing, huge 0-field struct gapsOf/putStruct,
 * ST_FLOAT clamp, and NULL part tid in stateConvertTemplate. */
static void securityHardeningChecks(void) {
    char err[300];
    StateStrings none = {0};

    /* 1. Out-of-order sound arena block whose reader offset l->hdr becomes negative must NOT write before pcSoundArena. */
    {
        static const char writerJson[] =
            "{\"version\": \"us\", \"sections\": {\"main.bss\": [4096, 4608]},"
            " \"regions\": {\"heapArena\": [65536, 65600]},"
            " \"types\": {"
            "   \"10\": {\"k\": \"int\", \"size\": 4, \"name\": \"u32\"},"
            "   \"15\": {\"k\": \"ptr\", \"size\": 8, \"fn\": false},"
            "   \"20\": {\"k\": \"arr\", \"of\": \"10\", \"n\": 120, \"size\": 480},"
            "   \"30\": {\"k\": \"struct\", \"size\": 64, \"name\": \"BigRec\", \"owner\": \"port\", \"fields\": ["
            "     {\"name\": \"a\", \"off\": 0, \"type\": \"10\"}]}},"
            " \"type_names\": {\"BigRec\": \"30\"},"
            " \"variables\": ["
            "   {\"name\": \"sentinelBefore\", \"addr\": 4096, \"size\": 16, \"module\": \"main\", \"section\": \"bss\", \"retail\": null, \"tid\": \"10\"},"
            "   {\"name\": \"heapFirstBlockData\", \"addr\": 4112, \"size\": 8, \"module\": \"main\", \"section\": \"bss\", \"retail\": null, \"tid\": \"15\"},"
            "   {\"name\": \"pcSoundArena\", \"addr\": 4128, \"size\": 480, \"module\": \"main\", \"section\": \"bss\", \"retail\": null, \"tid\": \"20\"}],"
            " \"heap_types\": {\"11111111\": {\"name\": \"BigRec\", \"spec\": {\"tid\": \"30\"}}}}";
        /* Reader has BigRec shrunk from 64 to 16 bytes -> Block 1's negative gap pushes l[1].hdr < 0! */
        static const char readerJson[] =
            "{\"version\": \"us\", \"sections\": {\"main.bss\": [4096, 4608]},"
            " \"regions\": {\"heapArena\": [65536, 65600]},"
            " \"types\": {"
            "   \"10\": {\"k\": \"int\", \"size\": 4, \"name\": \"u32\"},"
            "   \"15\": {\"k\": \"ptr\", \"size\": 8, \"fn\": false},"
            "   \"20\": {\"k\": \"arr\", \"of\": \"10\", \"n\": 120, \"size\": 480},"
            "   \"30\": {\"k\": \"struct\", \"size\": 16, \"name\": \"BigRec\", \"owner\": \"port\", \"fields\": ["
            "     {\"name\": \"a\", \"off\": 0, \"type\": \"10\"}]}},"
            " \"type_names\": {\"BigRec\": \"30\"},"
            " \"variables\": ["
            "   {\"name\": \"sentinelBefore\", \"addr\": 4096, \"size\": 16, \"module\": \"main\", \"section\": \"bss\", \"retail\": null, \"tid\": \"10\"},"
            "   {\"name\": \"heapFirstBlockData\", \"addr\": 4112, \"size\": 8, \"module\": \"main\", \"section\": \"bss\", \"retail\": null, \"tid\": \"15\"},"
            "   {\"name\": \"pcSoundArena\", \"addr\": 4128, \"size\": 480, \"module\": \"main\", \"section\": \"bss\", \"retail\": null, \"tid\": \"20\"}],"
            " \"heap_types\": {\"11111111\": {\"name\": \"BigRec\", \"spec\": {\"tid\": \"30\"}}}}";
        StateSchema* ws = stateSchemaParse(writerJson, strlen(writerJson), err, sizeof err);
        StateSchema* rs = stateSchemaParse(readerJson, strlen(readerJson), err, sizeof err);
        check(ws && rs, "parse out-of-order sound arena schemas");
        if (ws && rs) {
            uint8_t wbss[512] = {0}, tbss[512] = {0}, heap[64] = {0};
            put32(wbss, 0xCAFEBABE); /* sentinelBefore at 4096 (off 0) */
            put64(wbss + 16, 65536 + 16); /* heapFirstBlockData -> end marker at heap[0] */
            put32(heap + 8, 1u << 21);    /* heap end marker */
            /* Block 0 at hdr=0, size=64 (1 BigRec -> prevEnd=96), next=hdr 32 (gap = 32 - 96 = -64).
             * In reader BigRec shrinks to 16 -> prevEnd=48 -> l[1].hdr = 48 - 64 = -16 < 0! */
            uint8_t* a = wbss + 32;
            put64(a + 0, 0x1111); /* tag/unused */
            put64(a + 8, 4128 + 32 + 64); /* end of Block 0 (size = 64, 1 BigRec) */
            put64(a + 16, 4128 + 32);     /* next = hdr 32 (out of order! gap = 32 - 96 = -64) */
            put32(a + 24, 0x11111111u);   /* BigRec */
            put32(a + 32, 0x12345678u);   /* Block 0 field a */
            /* Block 1 at hdr=32: size=16 (end=4128+32+32+16=4208), next=0 */
            put64(a + 32 + 8, 4128 + 32 + 32 + 16);
            put64(a + 32 + 16, 0);
            put32(a + 32 + 24, 0);
            Bytes w = {0}, t = {0};
            chunk(&w, "mem.main.bss", wbss, sizeof wbss);
            chunk(&w, "mem.heap", heap, sizeof heap);
            chunk(&t, "mem.main.bss", tbss, sizeof tbss);
            chunk(&t, "mem.heap", heap, sizeof heap);
            StateConvertSide wa = {w.p, w.n, ws, none}, wb = {t.p, t.n, rs, none};
            StateConvertResult r;
            int ok = stateConvert(&wa, &wb, 0, &r, err, sizeof err);
            check(ok, "out-of-order sound arena with negative reader hdr converts safely");
            if (ok) {
                /* mem.main.bss is the first chunk: head is 1 + 12 + 4 = 17 bytes. */
                const uint8_t* outBss = r.body + 17;
                check(get32(outBss) == 0xCAFEBABE, "negative arena hdr does not overwrite preceding BSS variable");
                check(warningCount(r.decodeWarnings, r.decodeWarningCount,
                                   "sound arena block past the arena's end (left out)") == 1,
                      "negative arena hdr is dropped with a decode warning");
            }
            stateConvertResultFree(&r);
            free(w.p);
            free(t.p);
        }
        stateSchemaFree(ws);
        stateSchemaFree(rs);
    }

    /* 2. varLost partial default over a writer BSS gap zeroes all non-default fields of the new reader variable. */
    {
        static const char writerJson[] =
            "{\"version\": \"us\", \"sections\": {\"main.bss\": [0, 16]},"
            " \"types\": {\"20\": {\"k\": \"int\", \"size\": 4, \"name\": \"u32\"}},"
            " \"variables\": [{\"name\": \"head\", \"addr\": 0, \"size\": 4, \"module\": \"main\", \"section\": \"bss\", \"retail\": null, \"tid\": \"20\"}]}";
        static const char readerJson[] =
            "{\"version\": \"us\", \"sections\": {\"main.bss\": [0, 16]},"
            " \"types\": {\"20\": {\"k\": \"int\", \"size\": 4, \"name\": \"u32\"},"
            "             \"10\": {\"k\": \"struct\", \"size\": 12, \"name\": \"PairDef\", \"owner\": \"port\", \"fields\": ["
            "               {\"name\": \"a\", \"off\": 0, \"type\": \"20\", \"retail\": null},"
            "               {\"name\": \"b\", \"off\": 4, \"type\": \"20\", \"retail\": null},"
            "               {\"name\": \"c\", \"off\": 8, \"type\": \"20\", \"retail\": null}]}},"
            " \"variables\": [{\"name\": \"head\", \"addr\": 0, \"size\": 4, \"module\": \"main\", \"section\": \"bss\", \"retail\": null, \"tid\": \"20\"},"
            "                 {\"name\": \"added\", \"addr\": 4, \"size\": 12, \"module\": \"main\", \"section\": \"bss\", \"retail\": null, \"tid\": \"10\"}],"
            " \"rules\": {\"language\": 1, \"revision\": 1, \"list\": ["
            "   {\"kind\": \"default\", \"type\": \"PairDef\", \"tids\": [\"10\"], \"field\": \"pc:b\", \"value\": 42}]}}";
        StateSchema* ws = stateSchemaParse(writerJson, strlen(writerJson), err, sizeof err);
        StateSchema* rs = stateSchemaParse(readerJson, strlen(readerJson), err, sizeof err);
        check(ws && rs, "parse partial-default BSS gap schemas");
        if (ws && rs) {
            uint8_t wbss[16], tbss[16];
            memset(wbss, 0xAA, sizeof wbss);
            put32(wbss, 0x11223344);
            memset(tbss, 0xEE, sizeof tbss);
            Bytes w = {0}, t = {0};
            chunk(&w, "mem.main.bss", wbss, sizeof wbss);
            chunk(&t, "mem.main.bss", tbss, sizeof tbss);
            StateConvertSide wa = {w.p, w.n, ws, none}, wb = {t.p, t.n, rs, none};
            StateConvertResult r;
            int ok = stateConvert(&wa, &wb, 0, &r, err, sizeof err);
            check(ok, "new BSS struct with partial default converts");
            if (ok) {
                const uint8_t* d = r.body + (t.n - sizeof tbss);
                check(get32(d) == 0x11223344 && get32(d + 4) == 0 && get32(d + 8) == 42 && get32(d + 12) == 0,
                      "new BSS struct zeroes non-default fields instead of keeping writer BSS gap bytes");
            }
            stateConvertResultFree(&r);
            free(w.p);
            free(t.p);
        }
        stateSchemaFree(ws);
        stateSchemaFree(rs);
    }

    /* 3. AV_SEL selected union zeroes unused tail bytes when a smaller view is active. */
    {
        static const char json[] =
            "{\"version\": \"us\", \"sections\": {\"main.data\": [0, 24]},"
            " \"types\": {"
            "   \"10\": {\"k\": \"int\", \"size\": 4, \"name\": \"u32\"},"
            "   \"20\": {\"k\": \"arr\", \"of\": \"10\", \"n\": 4, \"size\": 16},"
            "   \"30\": {\"k\": \"union\", \"size\": 16, \"name\": \"U\", \"owner\": \"port\", \"fields\": ["
            "     {\"name\": \"small\", \"off\": 0, \"type\": \"10\"},"
            "     {\"name\": \"big\", \"off\": 0, \"type\": \"20\"}]},"
            "   \"40\": {\"k\": \"struct\", \"size\": 24, \"name\": \"Holder\", \"owner\": \"port\", \"fields\": ["
            "     {\"name\": \"tag\", \"off\": 0, \"type\": \"10\"},"
            "     {\"name\": \"u\", \"off\": 8, \"type\": \"30\"}]}},"
            " \"variables\": [{\"name\": \"h\", \"addr\": 0, \"size\": 24, \"module\": \"main\", \"section\": \"data\", \"retail\": null, \"tid\": \"40\"}],"
            " \"unions\": {\"40\": {\"name\": \"Holder\", \"selector\": \"tag\", \"member\": \"u\", \"views\": [\"small\", \"big\"]}}}";
        StateSchema* ws = stateSchemaParse(json, strlen(json), err, sizeof err);
        StateSchema* rs = stateSchemaParse(json, strlen(json), err, sizeof err);
        check(ws && rs, "parse selected-union tail-zeroing schemas");
        if (ws && rs) {
            uint8_t wdata[24] = {0}, tdata[24];
            put32(wdata + 0, 0);          /* tag = 0 -> view "small" (4 bytes) */
            put32(wdata + 8, 0x12345678); /* small value */
            put64(wdata + 12, UINT64_C(0xDEADBEEFCAFEBABE)); /* stale tail bytes from "big" */
            put32(wdata + 20, 0x99887766);
            memset(tdata, 0xEE, sizeof tdata);
            Bytes w = {0}, t = {0};
            chunk(&w, "mem.main.data", wdata, sizeof wdata);
            chunk(&t, "mem.main.data", tdata, sizeof tdata);
            StateConvertSide wa = {w.p, w.n, ws, none}, wb = {t.p, t.n, rs, none};
            StateConvertResult r;
            int ok = stateConvert(&wa, &wb, 0, &r, err, sizeof err);
            check(ok, "selected union with smaller active view converts");
            if (ok) {
                const uint8_t* d = r.body + (t.n - sizeof tdata);
                check(get32(d + 8) == 0x12345678 && get32(d + 12) == 0 && get32(d + 16) == 0 && get32(d + 20) == 0,
                      "selected union zeroes unused tail bytes past active view");
            }
            stateConvertResultFree(&r);
            free(w.p);
            free(t.p);
        }
        stateSchemaFree(ws);
        stateSchemaFree(rs);
    }

    /* 4. Huge 32 MiB 0-field struct in writer schema does not OOM in gapsOf or putStruct. */
    {
        static const char writerJson[] =
            "{\"version\": \"us\", \"sections\": {\"main.data\": [0, 16]},"
            " \"types\": {\"10\": {\"k\": \"struct\", \"size\": 33554432, \"name\": \"Huge\", \"owner\": \"port\", \"fields\": []}},"
            " \"variables\": [{\"name\": \"v\", \"addr\": 0, \"size\": 16, \"module\": \"main\", \"section\": \"data\", \"retail\": null, \"tid\": \"10\"}]}";
        static const char readerJson[] =
            "{\"version\": \"us\", \"sections\": {\"main.data\": [0, 16]},"
            " \"types\": {\"10\": {\"k\": \"struct\", \"size\": 16, \"name\": \"Huge\", \"owner\": \"port\", \"fields\": []}},"
            " \"variables\": [{\"name\": \"v\", \"addr\": 0, \"size\": 16, \"module\": \"main\", \"section\": \"data\", \"retail\": null, \"tid\": \"10\"}]}";
        StateSchema* ws = stateSchemaParse(writerJson, strlen(writerJson), err, sizeof err);
        StateSchema* rs = stateSchemaParse(readerJson, strlen(readerJson), err, sizeof err);
        check(ws && rs, "parse 32 MiB 0-field struct schemas");
        if (ws && rs) {
            uint8_t d[16] = {1, 2, 3, 4};
            Bytes w = {0}, t = {0};
            chunk(&w, "mem.main.data", d, sizeof d);
            chunk(&t, "mem.main.data", d, sizeof d);
            StateConvertSide wa = {w.p, w.n, ws, none}, wb = {t.p, t.n, rs, none};
            StateConvertResult r;
            int ok = stateConvert(&wa, &wb, 0, &r, err, sizeof err);
            check(ok, "32 MiB 0-field writer struct converts without OOM in gapsOf/putStruct");
            stateConvertResultFree(&r);
            free(w.p);
            free(t.p);
        }
        stateSchemaFree(ws);
        stateSchemaFree(rs);
    }

    /* 5. stateConvertTemplate with an untyped part variable (NULL ty) does not crash. */
    {
        static const char json[] =
            "{\"version\": \"us\", \"parts\": {\"hw\": \"system/hw.c\"},"
            " \"variables\": [{\"name\": \"untyped\", \"addr\": 4096, \"size\": 8, \"platform\": \"system/hw.c\", \"tid\": \"missing\"}]}";
        StateSchema* rs = stateSchemaParse(json, strlen(json), err, sizeof err);
        check(rs != NULL, "parse schema with untyped platform variable");
        if (rs) {
            uint8_t a[1] = {0}, b[16] = {0};
            Bytes now = {0}, w = {0};
            chunk(&now, "hw.untyped", a, 0); /* 0 == tsize(ST_NONE): exercises ty(&c->b, pt.tid) != NULL guard */
            chunk(&w, "hw.untyped", b, sizeof b);
            uint8_t* tmpl = NULL;
            size_t tmplSize = 0;
            int ok = stateConvertTemplate(now.p, now.n, rs, w.p, w.n, &tmpl, &tmplSize, err, sizeof err);
            check(ok && tmpl != NULL && tmplSize == w.n, "stateConvertTemplate handles NULL part tid safely");
            free(tmpl);
            free(now.p);
            free(w.p);
        }
        stateSchemaFree(rs);
    }

    /* 6. putStruct hitting MAX_WORK mid-gap-loop with tb <= 256 must not overflow small[256]. */
    {
        /* 33x4000 + 1x2785 writer unions burn ~268.42M of MAX_WORK (2^28 = 268,435,456) before decodeBody(pad),
         * leaving ~7.7k steps across 1500 Pad elements (~10.5k steps). Each Pad element spends 7 steps (odd: put +
         * list step + 5 gap checks k=0..4) while each extra byte variable x spends 2 steps (gcd(2,7)=1), so
         * padCount=0..6 hits every phase mod 7 and guarantees one run exhausts MAX_WORK at k=4 with any==1 and
         * len==tb==12 (writer has 100x3=300 B of gaps > small[256]). */
        size_t cap = 8 << 20;
        char* wj = malloc(cap);
        char* rj = malloc(cap);
        uint8_t* wd = malloc(1700000);
        uint8_t* rd = calloc(1, 64000);
        if (wj && rj && wd && rd) {
            memset(wd, 0x5A, 1700000);
            int allOk = 1;
            for (int padCount = 0; padCount < 7 && allOk; padCount++) {
                int wn = snprintf(wj, cap,
                                  "{\"version\":\"us\",\"sections\":{\"main.data\":[0,1700000]},"
                                  "\"types\":{\"1\":{\"k\":\"int\",\"size\":1,\"signed\":false}");
                int rn = snprintf(rj, cap,
                                  "{\"version\":\"us\",\"sections\":{\"main.data\":[0,64000]},"
                                  "\"types\":{\"1\":{\"k\":\"int\",\"size\":1,\"signed\":false}");
                for (int u = 0; u < 34; u++) {
                    int fields = u < 33 ? 4000 : 2785;
                    wn += snprintf(wj + wn, cap - (size_t)wn,
                                   ",\"u%d\":{\"k\":\"union\",\"size\":4,\"name\":\"U%d\",\"owner\":\"port\",\"fields\":[",
                                   u, u);
                    for (int i = 0; i < fields; i++) {
                        wn += snprintf(wj + wn, cap - (size_t)wn, "%s{\"name\":\"f%d\",\"off\":0,\"type\":\"1\",\"retail\":null}",
                                       i ? "," : "", i);
                    }
                    wn += snprintf(wj + wn, cap - (size_t)wn, "]}");
                    rn += snprintf(rj + rn, cap - (size_t)rn,
                                   ",\"u%d\":{\"k\":\"union\",\"size\":4,\"name\":\"U%d\",\"owner\":\"port\",\"fields\":["
                                   "{\"name\":\"f0\",\"off\":0,\"type\":\"1\",\"retail\":null}]}",
                                   u, u);
                }
                wn += snprintf(wj + wn, cap - (size_t)wn,
                               ",\"p\":{\"k\":\"struct\",\"size\":400,\"name\":\"Pad\",\"owner\":\"port\",\"fields\":[");
                for (int i = 0; i < 100; i++) {
                    wn += snprintf(wj + wn, cap - (size_t)wn, "%s{\"name\":\"g%d\",\"off\":%d,\"type\":\"1\",\"retail\":null}",
                                   i ? "," : "", i, i * 4);
                }
                wn += snprintf(wj + wn, cap - (size_t)wn,
                               "]},\"pa\":{\"k\":\"arr\",\"of\":\"p\",\"n\":1500,\"size\":600000}},\"variables\":[");
                rn += snprintf(rj + rn, cap - (size_t)rn,
                               ",\"p\":{\"k\":\"struct\",\"size\":12,\"name\":\"Pad\",\"owner\":\"port\",\"fields\":[]},"
                               "\"pa\":{\"k\":\"arr\",\"of\":\"p\",\"n\":1500,\"size\":18000}},\"variables\":[");
                for (int u = 0; u < 34; u++) {
                    wn += snprintf(wj + wn, cap - (size_t)wn,
                                   "{\"name\":\"b%d\",\"addr\":%d,\"size\":4,\"module\":\"main\",\"section\":\"data\",\"retail\":null,\"tid\":\"u%d\"},",
                                   u, u * 4, u);
                    rn += snprintf(rj + rn, cap - (size_t)rn,
                                   "{\"name\":\"b%d\",\"addr\":%d,\"size\":4,\"module\":\"main\",\"section\":\"data\",\"retail\":null,\"tid\":\"u%d\"},",
                                   u, u * 4, u);
                }
                for (int x = 0; x < padCount; x++) {
                    wn += snprintf(wj + wn, cap - (size_t)wn,
                                   "{\"name\":\"x%d\",\"addr\":%d,\"size\":1,\"module\":\"main\",\"section\":\"data\",\"retail\":null,\"tid\":\"1\"},",
                                   x, 200 + x);
                    rn += snprintf(rj + rn, cap - (size_t)rn,
                                   "{\"name\":\"x%d\",\"addr\":%d,\"size\":1,\"module\":\"main\",\"section\":\"data\",\"retail\":null,\"tid\":\"1\"},",
                                   x, 200 + x);
                }
                wn += snprintf(wj + wn, cap - (size_t)wn,
                               "{\"name\":\"pad\",\"addr\":256,\"size\":600000,\"module\":\"main\",\"section\":\"data\",\"retail\":null,\"tid\":\"pa\"}]}");
                rn += snprintf(rj + rn, cap - (size_t)rn,
                               "{\"name\":\"pad\",\"addr\":256,\"size\":18000,\"module\":\"main\",\"section\":\"data\",\"retail\":null,\"tid\":\"pa\"}]}");

                StateSchema* ws = stateSchemaParse(wj, (size_t)wn, err, sizeof err);
                StateSchema* rs = stateSchemaParse(rj, (size_t)rn, err, sizeof err);
                if (!ws || !rs) {
                    allOk = 0;
                } else {
                    Bytes w = {0}, t = {0};
                    chunk(&w, "mem.main.data", wd, 1700000);
                    chunk(&t, "mem.main.data", rd, 64000);
                    StateConvertSide wa = {w.p, w.n, ws, none}, wb = {t.p, t.n, rs, none};
                    StateConvertResult r;
                    int ok = stateConvert(&wa, &wb, 0, &r, err, sizeof err);
                    if (ok || strstr(err, "more to convert") == NULL) allOk = 0;
                    stateConvertResultFree(&r);
                    free(w.p);
                    free(t.p);
                }
                stateSchemaFree(ws);
                stateSchemaFree(rs);
            }
            check(allOk, "putStruct hitting MAX_WORK mid-gap-loop fails cleanly without stack overflow");
        }
        free(wd);
        free(rd);
        free(wj);
        free(rj);
    }

    /* 7. Sprite bytecode stack relocation charges spend(), keeps per-block callee memos across actors,
     *    and refuses a damaged heap with thousands of heavy actors promptly at MAX_WORK. */
    {
        static const char wJson[] =
            "{\"version\":\"us\",\"sections\":{\"main.data\":[4096,4112]},"
            "\"regions\":{\"heapArena\":[16384,540672]},"
            "\"types\":{\"u8\":{\"k\":\"int\",\"size\":1,\"signed\":false},"
            "\"s8\":{\"k\":\"int\",\"size\":1,\"signed\":true},"
            "\"i\":{\"k\":\"int\",\"size\":4,\"signed\":true},"
            "\"p\":{\"k\":\"ptr\",\"size\":8,\"fn\":false,\"to\":\"u8\"},"
            "\"st\":{\"k\":\"arr\",\"of\":\"u8\",\"n\":16,\"size\":16},"
            "\"item\":{\"k\":\"struct\",\"size\":16,\"name\":\"Item\",\"owner\":\"game\",\"fields\":["
            "  {\"name\":\"v\",\"off\":0,\"type\":\"i\",\"retail\":0}]},"
            "\"actor\":{\"k\":\"struct\",\"size\":32,\"name\":\"SpriteActorCore\",\"owner\":\"game\",\"fields\":["
            "  {\"name\":\"m64_spriteByteCode\",\"off\":0,\"type\":\"p\",\"retail\":100},"
            "  {\"name\":\"m8C_stackPosition\",\"off\":8,\"type\":\"s8\",\"retail\":140},"
            "  {\"name\":\"m8E_stack\",\"off\":10,\"type\":\"st\",\"retail\":142}]}},"
            "\"type_names\":{\"Item\":\"item\",\"SpriteActorCore\":\"actor\"},"
            "\"variables\":[{\"name\":\"heapFirstBlockData\",\"addr\":4096,\"size\":8,\"module\":\"main\","
            "  \"section\":\"data\",\"retail\":null,\"tid\":\"p\"}],"
            "\"heap_types\":{\"1234abcd\":{\"name\":\"Item\",\"spec\":{\"tid\":\"item\"}},"
            "  \"2234abcd\":{\"name\":\"SpriteActorCore\",\"spec\":{\"tid\":\"actor\"}}}}";
        static const char rJson[] =
            "{\"version\":\"us\",\"sections\":{\"main.data\":[4096,4112]},"
            "\"regions\":{\"heapArena\":[16384,540672]},"
            "\"types\":{\"u8\":{\"k\":\"int\",\"size\":1,\"signed\":false},"
            "\"s8\":{\"k\":\"int\",\"size\":1,\"signed\":true},"
            "\"i\":{\"k\":\"int\",\"size\":4,\"signed\":true},"
            "\"p\":{\"k\":\"ptr\",\"size\":8,\"fn\":false,\"to\":\"u8\"},"
            "\"st\":{\"k\":\"arr\",\"of\":\"u8\",\"n\":16,\"size\":16},"
            "\"item\":{\"k\":\"struct\",\"size\":48,\"name\":\"Item\",\"owner\":\"game\",\"fields\":["
            "  {\"name\":\"v\",\"off\":0,\"type\":\"i\",\"retail\":0}]},"
            "\"actor\":{\"k\":\"struct\",\"size\":32,\"name\":\"SpriteActorCore\",\"owner\":\"game\",\"fields\":["
            "  {\"name\":\"m64_spriteByteCode\",\"off\":0,\"type\":\"p\",\"retail\":100},"
            "  {\"name\":\"m8C_stackPosition\",\"off\":8,\"type\":\"s8\",\"retail\":140},"
            "  {\"name\":\"m8E_stack\",\"off\":10,\"type\":\"st\",\"retail\":142}]}},"
            "\"type_names\":{\"Item\":\"item\",\"SpriteActorCore\":\"actor\"},"
            "\"variables\":[{\"name\":\"heapFirstBlockData\",\"addr\":4096,\"size\":8,\"module\":\"main\","
            "  \"section\":\"data\",\"retail\":null,\"tid\":\"p\"}],"
            "\"heap_types\":{\"1234abcd\":{\"name\":\"Item\",\"spec\":{\"tid\":\"item\"}},"
            "  \"2234abcd\":{\"name\":\"SpriteActorCore\",\"spec\":{\"tid\":\"actor\"}}}}";
        StateSchema* ws = stateSchemaParse(wJson, strlen(wJson), err, sizeof err);
        StateSchema* rs = stateSchemaParse(rJson, strlen(rJson), err, sizeof err);
        check(ws && rs, "parse sprite stack work-limit schemas");
        if (ws && rs) {
            const uint32_t heapSize = 524288;
            uint8_t* heap = calloc(1, heapSize);
            uint8_t* emptyHeap = calloc(1, heapSize);
            uint8_t data[16] = {0};
            put64(data, 16384 + 16);
            if (heap && emptyHeap) {
                /* 7a. 2,000 actors sharing 40 callees on a 290-byte runway: per-block memo lets this succeed fast. */
                {
                    const uint32_t bItem = 16, bCode = 48, codeSz = 512;
                    const uint32_t nActors = 2000;
                    const uint32_t bActs = bCode + codeSz + 16;
                    const uint32_t bFree = bActs + nActors * 32 + 16;
                    const uint32_t bEnd = bFree + 256 + 16;
                    memset(heap, 0, heapSize);
                    put64(heap + bItem - 16, 16384 + bCode);
                    put32(heap + bItem - 8, 2u << 21);
                    put32(heap + bItem - 4, 0x1234abcdu);
                    put64(heap + bCode - 16, 16384 + bActs);
                    put32(heap + bCode - 8, 2u << 21);
                    put32(heap + bCode - 4, 0);
                    put64(heap + bActs - 16, 16384 + bFree);
                    put32(heap + bActs - 8, 2u << 21);
                    put32(heap + bActs - 4, 0x2234abcdu);
                    put64(heap + bFree - 16, 16384 + bEnd);
                    put32(heap + bFree - 8, 0);
                    put32(heap + bFree - 4, 0);
                    put64(heap + bEnd - 16, 16384 + bEnd);
                    put32(heap + bEnd - 8, 1u << 21);
                    put32(heap + bEnd - 4, 0);
                    uint8_t* code = heap + bCode;
                    code[0] = 0xE2;
                    code[1] = 6;
                    code[2] = 0;
                    code[3] = 0x8E;
                    uint32_t pos = 6;
                    const uint32_t runway = 6 + 40 * 3 + 1;
                    for (uint32_t k = 0; k < 40; k++) {
                        int16_t rel = (int16_t)((runway + k) - pos);
                        code[pos++] = 0xE2;
                        code[pos++] = (uint8_t)(rel & 0xFF);
                        code[pos++] = (uint8_t)((rel >> 8) & 0xFF);
                    }
                    code[pos++] = 0x85;
                    /* runway[0..288] = 0x00 (wait 1), runway[289] = 0x85 (ret) */
                    code[runway + 289] = 0x85;
                    uint32_t retOff = bCode + 3;
                    for (uint32_t i = 0; i < nActors; i++) {
                        uint8_t* a = heap + bActs + i * 32;
                        put64(a, 16384 + bCode + 6);
                        a[8] = 13;
                        a[10 + 13] = (uint8_t)(retOff & 0xFF);
                        a[10 + 14] = (uint8_t)((retOff >> 8) & 0xFF);
                        a[10 + 15] = (uint8_t)((retOff >> 16) & 0xFF);
                    }
                    Bytes w = {0}, t = {0};
                    chunk(&w, "mem.main.data", data, sizeof data);
                    chunk(&w, "mem.heap", heap, heapSize);
                    chunk(&t, "mem.main.data", data, sizeof data);
                    chunk(&t, "mem.heap", emptyHeap, heapSize);
                    StateConvertSide wa = {w.p, w.n, ws, none}, wb = {t.p, t.n, rs, none};
                    StateConvertResult r;
                    int ok = stateConvert(&wa, &wb, 0, &r, err, sizeof err);
                    check(ok, "2,000 sprite actors sharing 40 callees convert cleanly with per-block memo");
                    if (ok) {
                        const uint8_t* rh = r.body + (t.n - heapSize);
                        const uint8_t* last = rh + bActs + 32 + (nActors - 1) * 32;
                        uint32_t got = (uint32_t)last[23] | ((uint32_t)last[24] << 8) | ((uint32_t)last[25] << 16);
                        check(got == retOff + 32, "shared-memo sprite actors all relocate their return offset");
                    }
                    stateConvertResultFree(&r);
                    free(w.p);
                    free(t.p);
                }
                /* 7b. 5,000 actors each walking a 4,000-op straight-line runway: exceeds MAX_WORK promptly. */
                {
                    const uint32_t bItem = 16, bCode = 48, codeSz = 4096;
                    const uint32_t nActors = 5000;
                    const uint32_t bActs = bCode + codeSz + 16;
                    const uint32_t bFree = bActs + nActors * 32 + 16;
                    const uint32_t bEnd = bFree + 256 + 16;
                    memset(heap, 0, heapSize);
                    put64(heap + bItem - 16, 16384 + bCode);
                    put32(heap + bItem - 8, 2u << 21);
                    put32(heap + bItem - 4, 0x1234abcdu);
                    put64(heap + bCode - 16, 16384 + bActs);
                    put32(heap + bCode - 8, 2u << 21);
                    put32(heap + bCode - 4, 0);
                    put64(heap + bActs - 16, 16384 + bFree);
                    put32(heap + bActs - 8, 2u << 21);
                    put32(heap + bActs - 4, 0x2234abcdu);
                    put64(heap + bFree - 16, 16384 + bEnd);
                    put32(heap + bFree - 8, 0);
                    put32(heap + bFree - 4, 0);
                    put64(heap + bEnd - 16, 16384 + bEnd);
                    put32(heap + bEnd - 8, 1u << 21);
                    put32(heap + bEnd - 4, 0);
                    uint8_t* code = heap + bCode;
                    code[0] = 0xE2;
                    code[1] = 6;
                    code[2] = 0;
                    code[3] = 0x8E;
                    code[6 + 4000] = 0x85; /* 4,000 0x00 ops followed by 0x85 */
                    uint32_t retOff = bCode + 3;
                    for (uint32_t i = 0; i < nActors; i++) {
                        uint8_t* a = heap + bActs + i * 32;
                        put64(a, 16384 + bCode + 6);
                        a[8] = 13;
                        a[10 + 13] = (uint8_t)(retOff & 0xFF);
                        a[10 + 14] = (uint8_t)((retOff >> 8) & 0xFF);
                        a[10 + 15] = (uint8_t)((retOff >> 16) & 0xFF);
                    }
                    Bytes w = {0}, t = {0};
                    chunk(&w, "mem.main.data", data, sizeof data);
                    chunk(&w, "mem.heap", heap, heapSize);
                    chunk(&t, "mem.main.data", data, sizeof data);
                    chunk(&t, "mem.heap", emptyHeap, heapSize);
                    StateConvertSide wa = {w.p, w.n, ws, none}, wb = {t.p, t.n, rs, none};
                    StateConvertResult r;
                    int ok = stateConvert(&wa, &wb, 0, &r, err, sizeof err);
                    check(!ok && strstr(err, "more to convert") != NULL,
                          "damaged heap with 5,000 heavy sprite actors hits MAX_WORK promptly");
                    stateConvertResultFree(&r);
                    free(w.p);
                    free(t.p);
                }
            }
            free(heap);
            free(emptyHeap);
        }
        stateSchemaFree(ws);
        stateSchemaFree(rs);
    }
}

int main(int argc, char** argv) {
    if (argc > 1 && strcmp(argv[1], "convert") == 0) {
        return convertFiles(argc, argv);
    }
    convertChecks();
    endPacketChecks();
    numberChecks();
    hugeCountChecks();
    partMorePointerChecks();
    convertOptionChecks();
    noMemberUnionChecks();
    selectedUnionChecks();
    cameraTrackChecks();
    stringChecks();
    rulesChecks();
    historyChecks();
    reshapeChecks();
    bssGapChecks();
    repeatedChunkChecks();
    textPointerChecks(0);
    textPointerChecks(1);
    buttonTextPointerChecks();
    securityHardeningChecks();
    if (failures) {
        printf("stateconverttest: %d checks failed\n", failures);
        return 1;
    }
    printf("stateconverttest: all checks passed\n");
    return 0;
}
