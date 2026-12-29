/* Ask the game to open its main menu through the pad. Once there, let
 * mainMenuExecute handle the selection, including any refusal and Back. */
#include "shortcut.h"

/* As elsewhere in game/, keep the declarations usable without system headers. */
int netplayActive(void);
int portGameMode(void);
unsigned pcPadRegionalButtons(unsigned buttons);
extern u8 g_menuDisabled;
extern s32 g_menuIdToOpen, playerCanRun;
extern s16 worldmapExitVar0, worldmapExitVar1;
extern s32 worldmapFadeRunning, worldMapGearMode;
#if !VERSION_JP
s16 remapPadButtons(s32 buttons);
#endif

/* Live input. The platform keeps it across the menu overlay load. */
static struct MenuShortcut {
    u8 entry;
    unsigned button;
    int hold, timeout;
} shortcut;

int menuShortcutAllowed(void) {
    if (netplayActive() || menuShortcutScripted() || menuShortcutInMenu()) return 0;
    switch (portGameMode()) {
    case 1:
        return !g_menuDisabled && g_menuIdToOpen == 0xff && playerCanRun == 1;
    case 3:
        /* On the Yggdrasil the same button can take the party to the deck. */
        return worldmapExitVar0 == -1 && worldmapExitVar1 == -1 && !worldmapFadeRunning &&
               worldMapGearMode >= 1 && worldMapGearMode <= 3;
    default:
        return 0;
    }
}

void menuShortcutAsk(int entry) {
    unsigned bit;
    if (entry < 1 || entry > 6 || !menuShortcutAllowed()) return;
    /* Find the raw button whose path through fillBuffer and the game's
     * own button setup ends at Menu. A room samples only every 2-4 blanks. */
    for (bit = 1; bit <= 0x80; bit <<= 1) {
        unsigned mapped = pcPadRegionalButtons(bit);
#if !VERSION_JP
        mapped = remapPadButtons(mapped);
#endif
        if (mapped & 0x10) {
            shortcut = (struct MenuShortcut){.entry = entry, .button = bit, .hold = 6, .timeout = 60};
            return;
        }
    }
}

void menuShortcutClear(void) {
    shortcut = (struct MenuShortcut){0};
}

/* Check again if a session or replay started since the request. */
static int pending(void) {
    if (!shortcut.entry) return 0;
    if (!netplayActive() && !menuShortcutScripted()) return 1;
    menuShortcutClear();
    return 0;
}

unsigned menuShortcutPress(void) {
    if (!pending()) return 0;
    /* Only the wait for the game to accept the press is bounded. The fade
     * and disc load can take as long as they need. */
    if (!menuShortcutInMenu() && --shortcut.timeout == 0) {
        menuShortcutClear();
        return 0;
    }
    if (!shortcut.hold) return 0;
    shortcut.hold--;
    return shortcut.button;
}

int pcMenuShortcutTake(u8* entry) {
    if (!pending()) return 0;
    *entry = shortcut.entry;
    menuShortcutClear();
    return 1;
}
