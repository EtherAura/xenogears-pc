#ifdef PLATFORM_PC

#include "common.h"
#include "test/check.h"

u16 findInventoryCount(u8* ids, u8* counts, s32 n, u8 id);

static int checks;

int main(void) {
    u8 ids[] = { 17, 8, 17, 24 };
    u8 counts[] = { 0, 3, 9, 12 };
    u8 duplicateIds[] = { 17, 17 };
    u8 duplicateCounts[] = { 4, 9 };

    CHECK(findInventoryCount(ids, counts, 4, 17) == 0);
    CHECK(findInventoryCount(ids, counts, 4, 8) == 3);
    CHECK(findInventoryCount(ids, counts, 4, 24) == 12);
    CHECK(findInventoryCount(ids, counts, 4, 99) == 0);
    CHECK(findInventoryCount(ids, counts, 3, 24) == 0);
    CHECK(findInventoryCount(duplicateIds, duplicateCounts, 2, 17) == 4);

    printf("shop inventory count: %d checks passed\n", checks);
    return 0;
}

#endif
