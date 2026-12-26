#ifdef PLATFORM_PC

#include <string.h>

#include "main/dialog.h"
#include "main/game_state.h"
#include "main/memory.h"
#include "menu/menu.h"
#include "pc_gametext.h"

void setupReserveMembers(void);

static MenuContext_33C drawFlags = { .m30_partyMemberId = { 7, 0xFF, 2 } };
static MenuContext menuContext = {
    .m30C_characterAvailable = { [0] = 1, [2] = 1, [4] = 1, [7] = 1, [10] = 1, [11] = 1 },
    .m33C_drawFlags = &drawFlags,
};
MenuContext* gMenuContext = &menuContext;
GameState gameState;
s32 partyMenuInfocardNameU[6];
s32 partyMenuInfocardNameV[6];

static u16 textImage[0x28 * 13];
static int uploads;
static u8 shown[12];
static int rendered, wrong;

void* pcAllocTextImage(s32 size) { return textImage; }
s32 freeHeap(void* ptr) { return 0; }
u8* pcGameTextPartyName(s32 member, u8* saved) {
    if ((unsigned)member >= 12 || saved != gameState.m0_names[member]) {
        wrong++;
        return saved;
    }
    return &shown[member];
}
s32 renderString(u8* text, u16* image, s16 width, s32 odd) {
    if (text != &shown[rendered % 12] || odd != rendered % 2) wrong++;
    rendered++;
    return 0;
}
void LoadImage(RECT* rect, void* data) { uploads++; }
s32 DrawSync(s32 mode) { return 0; }

static int checks;
#include "test/check.h"

int main(void) {
    const u8 active[] = { 7, 0xFF, 2 };
    const u8 reserve[] = { 0, 4, 10, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

    memset(menuContext.m1E14_reserve, 0xAA, sizeof(menuContext.m1E14_reserve));
    setupReserveMembers();
    CHECK(memcmp(menuContext.m1E14_reserve, reserve, sizeof(menuContext.m1E14_reserve)) == 0);
    CHECK(memcmp(drawFlags.m30_partyMemberId, active, sizeof(drawFlags.m30_partyMemberId)) == 0);
    CHECK(uploads == 6);
    CHECK(rendered == 12 && wrong == 0);

    memset(menuContext.m30C_characterAvailable, 0, sizeof(menuContext.m30C_characterAvailable));
    uploads = 0;
    setupReserveMembers();
    for (unsigned int i = 0; i < sizeof(menuContext.m1E14_reserve); i++) {
        CHECK(menuContext.m1E14_reserve[i] == 0xFF);
    }
    CHECK(memcmp(drawFlags.m30_partyMemberId, active, sizeof(drawFlags.m30_partyMemberId)) == 0);
    CHECK(uploads == 6);
    CHECK(rendered == 24 && wrong == 0);

    printf("party reserve build: %d checks passed\n", checks);
    return 0;
}

#endif
