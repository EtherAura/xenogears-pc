#ifdef PLATFORM_PC

#include "main/game_state.h"
#include "menu/menu.h"

u16 getPartyEquippingItem(u8 item, u8 mode);

static MenuContext menuContext;
MenuContext* gMenuContext = &menuContext;
GameState gameState;
u16 shopMenu2Bitmask[16];

static int checks;
#define CHECK_CONTEXT fprintf(stderr, "%s: ", testName)
#include "test/check.h"

static int checkMask(const char* testName, u8 item, u8 mode, u16 expectedMask) {
    CHECK(getPartyEquippingItem(item, mode) == expectedMask);
    return 0;
}

int main(void) {
    for (unsigned int bit = 0; bit < sizeof(shopMenu2Bitmask) / sizeof(shopMenu2Bitmask[0]); bit++) {
        shopMenu2Bitmask[bit] = 1u << bit;
    }

    menuContext.m30C_characterAvailable[1] = 1;
    menuContext.m30C_characterAvailable[3] = 1;
    gameState.m26C_party[1].m6A_weaponModifier[4] = 0x31;
    gameState.m26C_party[2].m6A_weaponModifier[0] = 0x31;
    gameState.m26C_party[3].m6F_equipment[4] = 0x32;
    gameState.m26C_party[1].m6A_weaponModifier[0] = 0x32;
    gameState.m26C_party[1].m74_accessorySlots[2] = 0x31;
    gameState.m26C_party[3].m74_accessorySlots[2] = 0x31;

    if (checkMask("weapon modifier excludes unavailable character", 0x31, 0, 0x0002) ||
        checkMask("equipment ignores weapon modifier decoy", 0x32, 0, 0x0008) ||
        checkMask("accessory combines available characters", 0x31, 1, 0x000A) ||
        checkMask("mode 2 returns an empty mask", 0x31, 2, 0) ||
        checkMask("item zero returns an empty mask", 0, 0, 0)) {
        return 1;
    }

    printf("shop equipped item mask: %d checks passed\n", checks);
    return 0;
}

#endif
