/* The disc model conversions (convert.c) on a synthetic two-block model and a lone block: every native field
 * and pointer, where the dynamic-vertex tables go, the typed ranges recorded, the prim-buffer check, the
 * re-conversion that keeps the native copy, the lone block in and outside the heap, and pcFreeModel. */
#include <stdio.h>
#include <string.h>
#include "../convert.c"

static int checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

/* Stubs: only what convert.c links against. */
static uptr arena[1024];                 /* allocateHeap's bump arena */
static s32 arenaUsed;                    /* bytes */
static s32 allocations, lastAllocSize, lastAllocFlags;
static const char* pendingName;          /* PC_HEAP_OF's type, taken by allocateHeap */
static const char* lastAllocName;
static void* lastFreed;
static s32 frees;
static s32 unsupported;
static s32 unsupportedAtRecord;          /* records made when pcHeapUnsupported was last called */
static u8* primBase;                     /* the offsets' base for the prim-buffer stubs */
static s32 primCalls, retailCalls;
static uptr heapRegion[128];             /* what portHeapStart/portHeapEnd call the heap */

typedef struct {
    const void* at;
    const char* name;
    s32 count;
} Record;
static Record records[16];
static s32 recordCount;

s32 pcHeapRequest(s32 nativeSize, s32 retailSize) {
    CHECK(retailSize == PC_HEAP_NATIVE_ONLY);
    return nativeSize;
}
s32 pcHeapRequestType(const char* name, s32 size) {
    pendingName = name;
    return size;
}
void* allocateHeap(s32 size, s32 flags) {
    void* p = (u8*)arena + arenaUsed;
    allocations++;
    lastAllocSize = size;
    lastAllocFlags = flags;
    lastAllocName = pendingName;
    pendingName = NULL;
    arenaUsed += (size + 15) & ~15;
    CHECK(arenaUsed <= (s32)sizeof(arena));
    memset(p, 0xA5, size); /* a fresh block's bytes are not zero */
    return p;
}
s32 freeHeap(void* ptr) {
    frees++;
    lastFreed = ptr;
    return 1;
}
void pcHeapUnsupported(void) {
    unsupported++;
    unsupportedAtRecord = recordCount;
}
void pcStateAt(const void* at, const char* name, s32 count) {
    CHECK(recordCount < 16);
    if (recordCount < 16) {
        records[recordCount].at = at;
        records[recordCount].name = name;
        records[recordCount].count = count;
        recordCount++;
    }
}
static s32 meshOffset(u8* meshBlocks) { return (s32)(meshBlocks - primBase); }
s32 pcModelPrimBufferSize(u8* meshBlocks, s32 numMeshBlocks) {
    primCalls++;
    return meshOffset(meshBlocks) * 2 + numMeshBlocks;
}
s32 pcModelRetailPrimBufferSize(u8* meshBlocks, s32 numMeshBlocks) {
    retailCalls++;
    return meshOffset(meshBlocks) * 3 + numMeshBlocks;
}
unsigned char* portHeapStart(void) { return (unsigned char*)heapRegion; }
unsigned char* portHeapEnd(void) { return (unsigned char*)heapRegion + sizeof(heapRegion); }

static void reset(u8* base) {
    arenaUsed = allocations = lastAllocSize = lastAllocFlags = 0;
    pendingName = lastAllocName = NULL;
    lastFreed = NULL;
    frees = unsupported = primCalls = retailCalls = recordCount = 0;
    unsupportedAtRecord = -1;
    primBase = base;
    memset(pcStaticModelBlocks, 0, sizeof(pcStaticModelBlocks));
}

static int named(const Record* r, const void* at, const char* name, s32 count) {
    return r->at == at && strcmp(r->name, name) == 0 && r->count == count;
}

/* A disc block whose offsets start at `data` (from the base), with a dynamic-vertex table at `dyn` (0: none). */
static void putBlock(DiscModelBlock* d, u32 data, u16 seed, u32 dyn, s32 retailOff) {
    s32 j;
    d->m0_flags = 0x100 + seed;
    d->m2_numVertices = 20 + seed;
    d->m4_numPrims = 30 + seed;
    d->m6_numMeshBlocks = 2 + seed;
    d->m8_vertices = data;
    d->mC_normals = data + 0x10;
    d->m10_meshBlocks = data + 0x20;
    d->m14_displayList = data + 0x30;
    d->m18_instanceData = 0;
    d->m1C_dynamicVertices = dyn;
    for (j = 0; j < 8; j++) d->m20_boundingBox[j] = (s16)(seed * 100 - 400 + j * 37);
    d->m30_instanceDataSize = 0x40 + seed;
    d->m34_primBufferSize = (s32)(data + 0x20) * 3 + d->m6_numMeshBlocks + retailOff;
}

/* A dynamic-vertex table of count + 1 entries at `at` (from the base). */
static void putDynVerts(u8* base, u32 at, s32 count) {
    s32* src = (s32*)(base + at);
    DiscDynVertEntry* e = (DiscDynVertEntry*)(src + 1);
    s32 j;
    src[0] = count;
    for (j = 0; j <= count; j++) {
        e[j].m0_count = 5 + j;
        e[j].m4_positions = 0x40 + j * 8;
        e[j].m8_normals = 0x60 + j * 8;
    }
}

static void checkHeader(const ModelBlock* b, const DiscModelBlock* d, u8* base) {
    s32 j;
    CHECK(b->m0_flags == d->m0_flags);
    CHECK(b->m2_numVertices == d->m2_numVertices);
    CHECK(b->m4_numPrims == d->m4_numPrims);
    CHECK(b->m6_numMeshBlocks == d->m6_numMeshBlocks);
    CHECK(b->m18_instanceData == NULL);
    for (j = 0; j < 8; j++) CHECK(b->m20_boundingBox[j] == d->m20_boundingBox[j]);
    CHECK(b->m30_instanceDataSize == d->m30_instanceDataSize);
    CHECK(b->m34_primBufferSize == (s32)d->m10_meshBlocks * 2 + d->m6_numMeshBlocks);
    (void)base;
}

static void checkPointers(const ModelBlock* b, const DiscModelBlock* d, u8* base, void* dvAt) {
    CHECK((u8*)b->m8_vertices == base + d->m8_vertices);
    CHECK((u8*)b->mC_normals == base + d->mC_normals);
    CHECK(b->m10_meshBlocks == base + d->m10_meshBlocks);
    CHECK(b->m14_displayList == base + d->m14_displayList);
    if (d->m1C_dynamicVertices == 0) {
        CHECK(b->m1C_dynamicVertices == NULL);
    } else {
        s32* src = (s32*)(base + d->m1C_dynamicVertices);
        DiscDynVertEntry* e = (DiscDynVertEntry*)(src + 1);
        ModelDynVerts* dv = b->m1C_dynamicVertices;
        s32 j;
        CHECK((void*)dv == dvAt);
        CHECK(dv->m0_count == src[0]);
        for (j = 0; j <= src[0]; j++) {
            CHECK(dv->m4_entries[j].m0_count == e[j].m0_count);
            CHECK(dv->m4_entries[j].m4_positions == base + e[j].m4_positions);
            CHECK(dv->m4_entries[j].m8_normals == base + e[j].m8_normals);
        }
    }
}

static Model* nativeOf(u8* raw) {
    Model* m;
    memcpy(&m, raw + 8, sizeof(m));
    return m;
}

/* The model: count, flags, the native pointer's slot, two blocks at 0x10, their data from 0x100, block 0's
 * dynamic-vertex table (count 1: two entries) at 0x200. */
static uptr modelA[0x300 / sizeof(uptr)];
static uptr modelB[0x300 / sizeof(uptr)];

static void buildModel(u8* raw, s32 retailOff1) {
    DiscModelBlock* d = (DiscModelBlock*)(raw + 0x10);
    memset(raw, 0, 0x300);
    *(s32*)raw = 2;
    *(s32*)(raw + 4) = 0x1234;
    putBlock(&d[0], 0x100, 0, 0x200, 0);
    putBlock(&d[1], 0x180, 1, 0, retailOff1);
    putDynVerts(raw, 0x200, 1);
}

static void model(void) {
    u8* raw = (u8*)modelA;
    u8* copy = (u8*)modelB;
    DiscModelBlock* d = (DiscModelBlock*)(raw + 0x10);
    DiscModelBlock orig[2];
    Model* m;
    s32 tableSize = (s32)(sizeof(ModelDynVerts) - sizeof(ModelDynVertEntry) + 2 * sizeof(ModelDynVertEntry));
    s32 size = (s32)(sizeof(Model) + sizeof(ModelBlock)) + tableSize;
    u8* extra;

    /* Fresh. */
    buildModel(raw, 0);
    reset(raw);
    pcConvertModel(raw);
    m = nativeOf(raw);
    CHECK(m == (Model*)arena);
    CHECK(allocations == 1 && lastAllocSize == size && lastAllocFlags == 1);
    CHECK(lastAllocName != NULL && strcmp(lastAllocName, "Model") == 0);
    CHECK(m->m0_numBlocks == 2 && m->m4_flags == 0x1234 && m->m8 == 0 && m->mC == 0);
    extra = (u8*)&m->m10_blocks[2];
    checkHeader(&m->m10_blocks[0], &d[0], raw);
    checkHeader(&m->m10_blocks[1], &d[1], raw);
    checkPointers(&m->m10_blocks[0], &d[0], raw, extra);
    checkPointers(&m->m10_blocks[1], &d[1], raw, NULL);
    CHECK(extra + tableSize == (u8*)m + size);
    CHECK(primCalls == 2 && retailCalls == 2 && unsupported == 0);
    CHECK(recordCount == 2);
    CHECK(named(&records[0], extra, "ModelDynVerts", 1));
    CHECK(named(&records[1], raw + 8, "Model*", 1));
    CHECK(pcModelBlocks(raw) == m->m10_blocks);
    CHECK(pcModelBlockPrimBufferSize(&m->m10_blocks[1]) == 0x1A0 * 2 + 3);

    /* Re-conversion (the gear loader's copy): the native copy stays, its header too; only the pointers and the
     * dynamic-vertex table move to the new bytes, and the prim-buffer sizes are not checked again. */
    memcpy(orig, d, sizeof(orig));
    memcpy(copy, raw, 0x300);
    d = (DiscModelBlock*)(copy + 0x10);
    d[0].m0_flags = 0x7777;
    d[1].m30_instanceDataSize = 0x7777;
    d[1].m34_primBufferSize += 1;
    *(s32*)(copy + 4) = 0x5555;
    reset(copy);
    pcConvertModel(copy);
    CHECK(nativeOf(copy) == m);
    CHECK(allocations == 0 && primCalls == 0 && retailCalls == 0 && unsupported == 0);
    CHECK(m->m0_numBlocks == 2 && m->m4_flags == 0x1234);
    checkHeader(&m->m10_blocks[0], &orig[0], raw);
    checkHeader(&m->m10_blocks[1], &orig[1], raw);
    checkPointers(&m->m10_blocks[0], &d[0], copy, extra);
    checkPointers(&m->m10_blocks[1], &d[1], copy, NULL);
    CHECK(recordCount == 2);
    CHECK(named(&records[0], extra, "ModelDynVerts", 1));
    CHECK(named(&records[1], copy + 8, "Model*", 1));

    /* pcFreeModel frees the native copy and clears the slot; a second call frees nothing. */
    reset(copy);
    pcFreeModel(copy);
    CHECK(frees == 1 && lastFreed == m && nativeOf(copy) == NULL);
    pcFreeModel(copy);
    CHECK(frees == 1);

    /* A retail prim-buffer size that differs stops the retail heap's predictions, after that block's sizes. */
    buildModel(raw, 1);
    reset(raw);
    pcConvertModel(raw);
    CHECK(unsupported == 1);
    CHECK(unsupportedAtRecord == 1); /* after block 0's table, before the model's slot */
    CHECK(recordCount == 2);
}

/* A lone block: its offsets from itself, data from 0x40, its dynamic-vertex table (count 1) at 0x80. */
static uptr loneOutside[0x100 / sizeof(uptr)];

static void buildLone(u8* raw, s32 retailOff) {
    memset(raw, 0, 0x100);
    putBlock((DiscModelBlock*)raw, 0x40, 2, 0x80, retailOff);
    putDynVerts(raw, 0x80, 1);
}

static void lone(u8* raw, int inHeap) {
    DiscModelBlock orig;
    ModelBlock* b;
    u8 slot[8];
    s32 tableSize = (s32)(sizeof(ModelDynVerts) - sizeof(ModelDynVertEntry) + 2 * sizeof(ModelDynVertEntry));
    s32 i;

    buildLone(raw, 0);
    memcpy(&orig, raw, sizeof(orig));
    memcpy(slot, raw + 8, sizeof(slot));
    reset(raw);
    pcConvertModelBlock(raw);
    b = (ModelBlock*)arena;
    CHECK(allocations == 1 && lastAllocFlags == 1);
    CHECK(lastAllocSize == (s32)sizeof(ModelBlock) + tableSize);
    CHECK(lastAllocName != NULL && strcmp(lastAllocName, "ModelBlock") == 0);
    checkHeader(b, &orig, raw);
    checkPointers(b, &orig, raw, b + 1);
    CHECK(primCalls == 1 && retailCalls == 1 && unsupported == 0);
    CHECK(pcModelBlockOf(raw) == b);
    CHECK(named(&records[0], b + 1, "ModelDynVerts", 1));
    if (inHeap) {
        ModelBlock* kept;
        memcpy(&kept, raw + 8, sizeof(kept));
        CHECK(kept == b);
        CHECK(recordCount == 2);
        CHECK(named(&records[1], raw + 8, "ModelBlock*", 1));
        for (i = 0; i < 4; i++) CHECK(pcStaticModelBlocks[i].raw == NULL);
    } else {
        CHECK(memcmp(raw + 8, slot, sizeof(slot)) == 0); /* its bytes keep the disc offsets */
        CHECK(recordCount == 1);
        CHECK(pcStaticModelBlocks[0].raw == raw && pcStaticModelBlocks[0].block == b);
        for (i = 1; i < 4; i++) CHECK(pcStaticModelBlocks[i].raw == NULL);
    }

    /* A differing retail size: pcHeapUnsupported after the sizes, before the table's typed range. */
    buildLone(raw, -1);
    reset(raw);
    pcConvertModelBlock(raw);
    CHECK(unsupported == 1 && unsupportedAtRecord == 0);
    CHECK(pcModelBlockOf(raw) == (ModelBlock*)arena);

    /* No dynamic-vertex table: the block alone, no table range. */
    buildLone(raw, 0);
    ((DiscModelBlock*)raw)->m1C_dynamicVertices = 0;
    memcpy(&orig, raw, sizeof(orig));
    reset(raw);
    pcConvertModelBlock(raw);
    b = (ModelBlock*)arena;
    CHECK(lastAllocSize == (s32)sizeof(ModelBlock));
    checkHeader(b, &orig, raw);
    checkPointers(b, &orig, raw, NULL);
    CHECK(recordCount == (inHeap ? 1 : 0));
    CHECK(pcModelBlockOf(raw) == b);
}

int main(void) {
    model();
    lone((u8*)heapRegion, 1);
    lone((u8*)loneOutside, 0);
    if (failures) {
        fprintf(stderr, "modelconverttest: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("modelconverttest: %d checks passed\n", checks);
    return 0;
}
