#ifdef PLATFORM_PC

#include <string.h>

#include "main/game_state.h"
#include "menu/menu.h"
#include "pc_gameplay.h"

u8 swapPartyMember(u8 side, s32 row, s32 scroll, u8 prevSide, s32 prevRow, s32 prevScroll);

static MenuContext_33C drawFlags;
static MenuContext menuContext = { .m33C_drawFlags = &drawFlags };
MenuContext* gMenuContext = &menuContext;
GameState gameState;
u16 partyMenu2Bitmask[16];

static int checks;
#define CHECK_CONTEXT fprintf(stderr, "%s: ", testName)
#include "test/check.h"

enum { ACTIVE = 0, RESERVE = 1, ROW = 1, RESERVE_SCROLL = 2, EMPTY = 0xFF };
enum { LOCKED_OR_EMPTY, ROOM_REFUSES, ROOM_ALLOWS };
static int queries, allow;
static u8 proposed[3];

int pcFieldPartyChangeCanSwap(const u8 party[3]) {
    queries++;
    memcpy(proposed, party, sizeof proposed);
    return allow;
}

static int checkSwap(const char* testName, u8 secondSide, u16 lockMask, u8 activeCandidate, u8 reserveCandidate, int outcome) {
    const u8 activeBefore[] = { 0, activeCandidate, 4 };
    const u8 reserveBefore[] = { 1, 3, 5, reserveCandidate, EMPTY, EMPTY, EMPTY, EMPTY, EMPTY, EMPTY, EMPTY };
    const u8 activeAfter[] = { 0, 6, 4 };
    const u8 reserveAfter[] = { 1, 3, 5, 2, EMPTY, EMPTY, EMPTY, EMPTY, EMPTY, EMPTY, EMPTY };
    const u8 expectedResult = outcome == ROOM_ALLOWS;

    queries = 0;
    allow = outcome != ROOM_REFUSES;
    memcpy(drawFlags.m30_partyMemberId, activeBefore, sizeof(activeBefore));
    memcpy(menuContext.m1E14_reserve, reserveBefore, sizeof(reserveBefore));
    memcpy(gameState.m1D34_currentParty, activeBefore, sizeof(activeBefore));
    gameState.m2318_partyFrameLock = lockMask;

    u8 result;
    if (secondSide == RESERVE) {
        result = swapPartyMember(RESERVE, ROW, RESERVE_SCROLL, ACTIVE, ROW, 0);
    } else {
        result = swapPartyMember(ACTIVE, ROW, 0, RESERVE, ROW, RESERVE_SCROLL);
    }
    CHECK(result == expectedResult);
    CHECK(queries == (outcome != LOCKED_OR_EMPTY));
    if (queries) CHECK(!memcmp(proposed, activeAfter, sizeof proposed));
    CHECK(memcmp(drawFlags.m30_partyMemberId, expectedResult ? activeAfter : activeBefore,
                 sizeof(drawFlags.m30_partyMemberId)) == 0);
    CHECK(memcmp(menuContext.m1E14_reserve, expectedResult ? reserveAfter : reserveBefore,
                 sizeof(menuContext.m1E14_reserve)) == 0);
    CHECK(memcmp(gameState.m1D34_currentParty, activeBefore, sizeof(gameState.m1D34_currentParty)) == 0);
    if (expectedResult) {
        /* A second choice must include the first, still only on the cards. */
        const u8 nextParty[] = { 1, 6, 4 };
        CHECK(swapPartyMember(ACTIVE, 0, 0, RESERVE, 0, 0));
        CHECK(queries == 2 && !memcmp(proposed, nextParty, sizeof proposed));
        CHECK(!memcmp(drawFlags.m30_partyMemberId, nextParty, sizeof nextParty));
        CHECK(menuContext.m1E14_reserve[0] == 0);
        CHECK(!memcmp(gameState.m1D34_currentParty, activeBefore, sizeof activeBefore));
    }
    return 0;
}

int main(void) {
    for (unsigned int bit = 0; bit < sizeof(partyMenu2Bitmask) / sizeof(partyMenu2Bitmask[0]); bit++) {
        partyMenu2Bitmask[bit] = 1u << bit;
    }
    if (checkSwap("room refused reserve second", RESERVE, 0, 2, 6, ROOM_REFUSES) ||
        checkSwap("room refused active second", ACTIVE, 0, 2, 6, ROOM_REFUSES) ||
        checkSwap("active then reserve", RESERVE, 0, 2, 6, ROOM_ALLOWS) ||
        checkSwap("reserve then active", ACTIVE, 0, 2, 6, ROOM_ALLOWS) ||
        checkSwap("locked active ID", RESERVE, 1u << 2, 2, 6, LOCKED_OR_EMPTY) ||
        checkSwap("locked reserve ID", ACTIVE, 1u << 6, 2, 6, LOCKED_OR_EMPTY) ||
        checkSwap("empty reserve entry", RESERVE, 0, 2, EMPTY, LOCKED_OR_EMPTY) ||
        checkSwap("empty active entry", ACTIVE, 0, EMPTY, 6, LOCKED_OR_EMPTY)) {
        return 1;
    }

    printf("menu party swap: %d checks passed\n", checks);
    return 0;
}

#endif
