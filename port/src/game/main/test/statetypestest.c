/* The typed ranges canonical save states depend on (statetypes.c): the type names' hash, the heap's pending
 * type, pcStateAt's update and overflow, pcStateForget's compaction, and the menus' safe point ids. */
#include <stdio.h>
#include <string.h>
#include "../statetypes.c"

static int checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

/* Stubs: only what statetypes.c links against. */
void stateSafePark(void) {}
void pcBootResume(void) {}
void portTodo(const char* func, const char* why) { (void)func; (void)why; }

static u8 mem[RANGE_LIMIT + 16]; /* the addresses the ranges name */

static void reset(void) {
    memset(&pcStateRanges, 0, sizeof(pcStateRanges));
    pendingType = 0;
    menuHost = -1;
}

static void hashing(void) {
    CHECK(pcStateTypeId("") == 0x811C9DC5u);
    CHECK(pcStateTypeId("a") == 0xE40C292Cu); /* FNV-1a 32 of "a" */
    CHECK(pcStateTypeId("Model *") == pcStateTypeId("Model*"));
    CHECK(pcStateTypeId(" \tModel\n *\n") == pcStateTypeId("Model*"));
    CHECK(pcStateTypeId("Model") != pcStateTypeId("Model*"));
}

static void pending(void) {
    reset();
    CHECK(pcHeapTakeType() == 0);
    CHECK(pcHeapRequestType("Actor", 40) == 40);
    CHECK(pcHeapTakeType() == pcStateTypeId("Actor"));
    CHECK(pcHeapTakeType() == 0);
}

static void update(void) {
    reset();
    pcStateAt(mem + 1, "A", 1);
    pcStateAt(mem + 2, "B", 2);
    pcStateAt(mem + 1, "C", 5);
    CHECK(pcStateRanges.count == 2);
    CHECK(pcStateRanges.ranges[0].at == mem + 1);
    CHECK(pcStateRanges.ranges[0].type == pcStateTypeId("C"));
    CHECK(pcStateRanges.ranges[0].count == 5);
    CHECK(pcStateRanges.ranges[1].at == mem + 2 && pcStateRanges.ranges[1].count == 2);
    CHECK(pcStateRanges.ranges[2].at == 0 && pcStateRanges.ranges[2].type == 0);
    CHECK(pcStateRanges.overflow == 0);
}

static void overflow(void) {
    static StateRange before[RANGE_LIMIT];
    s32 i, same = 1;
    reset();
    for (i = 0; i < RANGE_LIMIT; i++) pcStateAt(mem + i, "T", i);
    CHECK(pcStateRanges.count == RANGE_LIMIT);
    CHECK(pcStateRanges.overflow == 0);
    memcpy(before, pcStateRanges.ranges, sizeof(before));
    pcStateAt(mem + RANGE_LIMIT, "U", 7); /* one new address too many */
    CHECK(pcStateRanges.overflow == 1);
    CHECK(pcStateRanges.count == RANGE_LIMIT);
    /* no entry changed, the last one included: the new address went nowhere (ranges[count] would be past the array) */
    CHECK(memcmp(before, pcStateRanges.ranges, sizeof(before)) == 0);
    CHECK(pcStateRanges.ranges[RANGE_LIMIT - 1].at == mem + RANGE_LIMIT - 1);
    /* a full table still updates an address it holds */
    pcStateAt(mem + 10, "V", 99);
    CHECK(pcStateRanges.ranges[10].type == pcStateTypeId("V") && pcStateRanges.ranges[10].count == 99);
    CHECK(pcStateRanges.count == RANGE_LIMIT);
    for (i = 0; i < RANGE_LIMIT; i++) {
        if (i != 10 && pcStateRanges.ranges[i].at != mem + i) same = 0;
    }
    CHECK(same);
}

static void forget(void) {
    reset();
    pcStateAt(mem + 0, "A", 1);
    pcStateAt(mem + 5, "B", 2);
    pcStateAt(mem + 3, "C", 3);
    pcStateAt(mem + 8, "D", 4); /* == end: kept */
    pcStateAt(mem + 7, "E", 5);
    pcStateAt(mem + 2, "F", 6);
    pcStateForget(mem + 3, mem + 8); /* drops 5, 3, 7 */
    CHECK(pcStateRanges.count == 3);
    CHECK(pcStateRanges.ranges[0].at == mem + 0 && pcStateRanges.ranges[0].count == 1);
    CHECK(pcStateRanges.ranges[1].at == mem + 8 && pcStateRanges.ranges[1].count == 4);
    CHECK(pcStateRanges.ranges[1].type == pcStateTypeId("D"));
    CHECK(pcStateRanges.ranges[2].at == mem + 2 && pcStateRanges.ranges[2].count == 6);
    CHECK(pcStateRanges.ranges[3].at == 0 && pcStateRanges.ranges[3].type == 0 && pcStateRanges.ranges[3].count == 0);
    CHECK(pcStateRanges.ranges[4].at == 0 && pcStateRanges.ranges[4].type == 0 && pcStateRanges.ranges[4].count == 0);
    CHECK(pcStateRanges.ranges[5].at == 0 && pcStateRanges.ranges[5].type == 0 && pcStateRanges.ranges[5].count == 0);
    /* an empty interval drops nothing */
    pcStateForget(mem + 2, mem + 2);
    CHECK(pcStateRanges.count == 3);
    /* pcStateHeapFree is pcStateForget of [start, start + bytes) */
    pcStateHeapFree(mem + 0, 1);
    CHECK(pcStateRanges.count == 2);
    CHECK(pcStateRanges.ranges[0].at == mem + 8 && pcStateRanges.ranges[1].at == mem + 2);
    CHECK(pcStateRanges.ranges[2].at == 0 && pcStateRanges.ranges[2].count == 0);
}

static void heapFreeEmpty(void) {
    static u8 before[sizeof(pcStateRanges)];
    reset();
    pcStateRanges.overflow = 1; /* a marker the call must leave alone */
    memcpy(before, &pcStateRanges, sizeof(before));
    pcStateHeapFree(mem, sizeof(mem));
    CHECK(memcmp(before, &pcStateRanges, sizeof(before)) == 0);
    CHECK(pcStateRanges.count == 0);
}

static void menuSafeId(void) {
    reset();
    CHECK(pcMenuSafeId(3) == PC_SAFE_NONE);
    pcMenuHost(2);
    CHECK(pcMenuSafeId(3) == ((2 << 8) | 3));
    pcMenuHost(0);
    CHECK(pcMenuSafeId(5) == 5);
    pcMenuHost(-1);
    CHECK(pcMenuSafeId(5) == PC_SAFE_NONE);
}

int main(void) {
    hashing();
    pending();
    update();
    overflow();
    forget();
    heapFreeEmpty();
    menuSafeId();
    printf("statetypestest: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
