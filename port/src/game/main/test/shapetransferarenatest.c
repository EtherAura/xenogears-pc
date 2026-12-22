/*
 * The sprite arena's clear on the PC and a freed arena (xg-ux8up): the real
 * src/main/shape_transfer.c, with the heap and the state's typed ranges
 * recorded here.
 *
 * The PC zeroes the half the game switches to (clearShapeTransfertTableEntry),
 * so that a state's bytes do not depend on the frame before last. The game
 * also switches halves after it freed the arena: freeFieldData once, and the
 * world map's scene modes every frame, on the pointer and size the last field
 * left. The PS1 writes nothing there. The PC's clear wiped what the heap had
 * put at that address since: a block header in the mass driver's launch, and
 * the heap's next walk crashed.
 */
#include <string.h>

#include "common.h"
#include "main/memory.h"
#include "pc_retail_heap.h"
#include "pc_state.h"
#include "../../../test/check.h"

void allocateShapeTransfert(s32 size, s32 flags);
void freeShapeTransfert(void);
void clearShapeTransfertTableEntry(s32 index);
extern u8* shapeTransfertBuffer[2];
extern u8* shapeTransfertTableStart;
extern u8* shapeTransfertTableEnd;
extern u8* shapeTransfertTableCurrentEntry;

/* The PC doubles the size asked for (8-byte tags and pointers); the arena is two halves. */
enum { Size = 0x100, Half = Size * 2, Arena = Half * 2, Guard = 32 };

static int checks;
static u8 memory[2][Arena + Guard];
static u8* nextBlock;
static s32 allocatedSize;
static const void* freedBlock;
static int frees;
static int forgets;
static const void* forgotStart;
static const void* forgotEnd;

void* allocateHeap(s32 size, s32 flags) {
    (void)flags;
    allocatedSize = size;
    return nextBlock;
}

s32 freeHeap(void* p) {
    freedBlock = p;
    frees++;
    return 0;
}

s32 pcHeapRequestType(const char* name, s32 size) {
    (void)name;
    return size;
}

s32 pcHeapRequest(s32 nativeSize, s32 retailSize) {
    (void)retailSize;
    return nativeSize;
}

void pcStateForget(const void* start, const void* end) {
    forgotStart = start;
    forgotEnd = end;
    forgets++;
}

void resetSpriteTransfertList(void) {
}

void clearSpriteTransfertList(void) {
}

static int holds(const u8* p, int count, u8 value) {
    for (int i = 0; i < count; i++) {
        if (p[i] != value) {
            return 0;
        }
    }
    return 1;
}

/* The game's three pointers after a switch to half `index` of the arena at `arena`. */
static int switched(const u8* arena, int index) {
    return shapeTransfertTableStart == arena + index * Half && shapeTransfertTableCurrentEntry == shapeTransfertTableStart &&
           shapeTransfertTableEnd == shapeTransfertTableStart + Half;
}

int main(void) {
    u8* first = memory[0];
    u8* second = memory[1];

    memset(memory, 0xEE, sizeof(memory));

    /* No arena yet (a start straight into a scene): nothing to clear. */
    clearShapeTransfertTableEntry(0);
    CHECK(shapeTransfertTableStart == NULL && forgets == 0);

    /* An allocated arena: the half switched to starts from zeros and its typed ranges
     * are forgotten; the other half keeps the frame being drawn. */
    nextBlock = first;
    allocateShapeTransfert(Size, 0);
    CHECK(allocatedSize == Arena && shapeTransfertBuffer[0] == first && shapeTransfertBuffer[1] == first + Half);
    memset(first, 0xAA, Arena);
    clearShapeTransfertTableEntry(1);
    CHECK(switched(first, 1));
    CHECK(holds(first, Half, 0xAA) && holds(first + Half, Half, 0));
    CHECK(forgets == 1 && forgotStart == first + Half && forgotEnd == first + Arena);
    clearShapeTransfertTableEntry(0);
    CHECK(switched(first, 0));
    CHECK(holds(first, Arena, 0));
    CHECK(forgets == 2 && forgotStart == first && forgotEnd == first + Half);

    /* Freed: that memory is other blocks' now. The game still switches halves on the
     * old pointer (the PS1's three pointers stay as they were), and nothing is
     * written or forgotten. */
    freeShapeTransfert();
    CHECK(frees == 1 && freedBlock == first);
    memset(first, 0x55, Arena);
    for (int frame = 0; frame < 4; frame++) {
        clearShapeTransfertTableEntry(frame & 1);
        CHECK(switched(first, frame & 1));
        CHECK(holds(first, Arena, 0x55) && forgets == 2);
    }
    /* (freeFieldData frees it once more, and switches again) */
    freeShapeTransfert();
    clearShapeTransfertTableEntry(1);
    CHECK(frees == 2 && holds(first, Arena, 0x55) && forgets == 2);

    /* The next arena, elsewhere: cleared again, the old address left alone. */
    nextBlock = second;
    allocateShapeTransfert(Size, 0);
    CHECK(shapeTransfertBuffer[0] == second && shapeTransfertBuffer[1] == second + Half);
    memset(second, 0xAA, Arena);
    clearShapeTransfertTableEntry(0);
    CHECK(switched(second, 0));
    CHECK(holds(second, Half, 0) && holds(second + Half, Half, 0xAA));
    CHECK(forgets == 3 && forgotStart == second && forgotEnd == second + Half);
    CHECK(holds(first, Arena, 0x55));

    /* Never past the arena. */
    CHECK(holds(first + Arena, Guard, 0xEE) && holds(second + Arena, Guard, 0xEE));

    printf("Shape transfer arena: %d checks passed\n", checks);
    return 0;
}
