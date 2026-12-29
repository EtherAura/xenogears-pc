/* Exercise mainMenuExecute and its dispatcher with a synthetic party. Include
 * the pad to set up scripted input and run its real state-load hook. */
#include "system/pad.c"
#include "game/menu/shortcut.h"
#include "menu/menu.h"
#include "pc_heromenu.h"
#include "pc_speedup.h"
#include "pc_state.h"

static int checks, failures;
#include "test/check.h"

static int mode = 1, online;
static int comfort = 1, inMenu = 1, swapControls;
int pcGameplayMenuComfort(void) { return comfort; }
u16 newPadButtonForScripts, newPadButtonForScripts2, newPadButtonForDialogs, newPadButtonForDialogs2;
u16 newPadButtonForField, newPadButtonForField2;
u16 remappedPadButtons, remappedPadButtons2, remappedPadPressed, remappedPadPressed2, remappedPadRepeat, remappedPadRepeat2;
void saveInputs(void);
s32 loadInputFromVSyncBuffer(void);
u8 g_menuDisabled;
s32 g_menuIdToOpen = 0xff, playerCanRun = 1;
s16 worldmapExitVar0 = -1, worldmapExitVar1 = -1;
s32 worldmapFadeRunning, worldMapGearMode = 1;
int portGameMode(void) { return mode; }
int netplayActive(void) { return online; }
int settingsBool(const char* key, int def) {
    return !strcmp(key, "jp_controls_us") || !strcmp(key, "us_controls_jp") ? swapControls : def;
}
extern u8 dpadButtonMapping[8]; /* src/main/pad.c */

struct XgState { int loading; };
int xgStateLoading(const XgState* s) { return s->loading; }
void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {}
uint32_t hwVSyncCount(void) { return 0; }

static MenuContext_32C card;
static MenuContext_33C drawFlags;
static MenuContext_350 mainMenu;
static MenuContext menu = {
    .m32C_memoryCardContext = &card,
    .m33C_drawFlags = &drawFlags,
    .m350_mainMenu = &mainMenu,
};
MenuContext* gMenuContext = &menu;
u8 menuToEnter, menuReturnState0, menuVarUnk0, menuVarUnk1, processLoadSaveMenuVar0;
u8 saveGameMainMenuConfig2[8], mainMenuConfig2[8];
u32 mainMenuConfig[7][2];
s32 mainMenuConfig3[8];

void mainMenuExecute(void);
s32 pcResumeMenu(void) { return 0; }
void pcResumeDone(void) {}
s32 pcMenuSafeId(s32 sub) { return inMenu ? sub : PC_SAFE_NONE; }
void pcSafePoint(s32 where) {}
int pcHeroMenuOpen(void) { return 0; }
void resetCursorState(void) {}
void countField33C_C(u8 count, u8* arr) {}
void updateMenuSelection(u8 count, u8 sel, u32 (*config)[2]) {}
void updateMenuSelection2(s32 count, MenuContext_4E0* labels, void* config, s32* x, u8* flags, u8 sel, u8 base, u8 mode) {}
void j_setupMenuContext4E0(u8 count, MenuContext_4E0* p, void* config, u8* flags) {}
void processLoadSaveMenuSub1Alt2(void) {}
void processLoadSaveMenuSub2(u8 show, u8 hideGold) {}
void cleanupMainMenuSelection(u8 base) {}
void freeCharacterSwitchArrows(void) {}
void loadInitialGameState(void) { EXPECT(0); }
void pcGameIdNewGame(void) { EXPECT(0); }
u8 processSoundMenu(void) { EXPECT(0); return 0; }

static int draws, opened, page, refusals;
void menuDraw(void) {
    /* Down on the first draw (ordinary input when there is no request).
     * After backing out of the page, Back here leaves the main menu. */
    if (++draws > 2) {
        fprintf(stderr, "Back did not leave the main menu\n");
        exit(1);
    }
    menu.m325_menuButton = draws == 1 ? 3 : 5;
}

void playMenuSoundEffect(u8 sound) {
    EXPECT(sound == 4);
    refusals++;
}

static u8 visit(int entry) {
    EXPECT(draws == 1 && menu.m336_menuSelectedEntry == entry);
    EXPECT(mainMenu.m1192_dimmed == 1);
    page = entry;
    opened++;
    return 1; /* Back to the main menu */
}

u8 processLoadSaveMenu(u8 load, u8 arg) { EXPECT(!load); return visit(1); }
u8 openGearMenu(void) { return visit(2); }
u8 openEtherMenu(u8 slot, u8 arg) { return visit(3); }
u8 openItemMenu(void) { return visit(4); }
u8 openEquipMenu(u8 slot, u8 arg) { return visit(5); }
u8 openStatusMenu(void) { return visit(6); }

static void runMenu(int entry, int gears) {
    int refuse = entry == 2 && !gears;
    draws = opened = page = refusals = 0;
    menu.m336_menuSelectedEntry = 0;
    menu.m33B_numGears = gears;
    if (entry) menuShortcutAsk(entry);
    EXPECT(menuShortcutPress() == (entry ? 0x10 : 0));
    pcTransitionMenu(1);
    for (int i = 0; i < 32; i++) menuShortcutPress(); /* fade */
    mainMenuExecute();
    EXPECT(draws == 2 && !mainMenu.m1192_dimmed);
    EXPECT(refusals == refuse);
    EXPECT(opened == (entry != 0 && !refuse));
    EXPECT(page == (refuse ? 0 : entry));
    EXPECT(menu.m336_menuSelectedEntry == (entry ? entry : 1));
    EXPECT(!pcMenuShortcutTake(&menu.m336_menuSelectedEntry));
    pcTransitionMenu(0);
}

static void allowed(int yes) {
    u8 entry = 0;
    EXPECT(menuShortcutAllowed() == yes);
    menuShortcutAsk(4);
    EXPECT(pcMenuShortcutTake(&entry) == yes);
    EXPECT(entry == (yes ? 4 : 0));
}

static void gates(void) {
    for (mode = -1; mode <= 8; mode++) allowed(mode == 1 || mode == 3);
    mode = 1;
    g_menuDisabled = 1;
    allowed(0);
    g_menuDisabled = 0;
    g_menuIdToOpen = 0x80;
    allowed(0);
    g_menuIdToOpen = 0xff;
    playerCanRun = 0;
    allowed(0);
    playerCanRun = 2;
    allowed(0);
    playerCanRun = 1;
    allowed(1);

    mode = 3;
    for (worldMapGearMode = 0; worldMapGearMode <= 8; worldMapGearMode++)
        allowed(worldMapGearMode >= 1 && worldMapGearMode <= 3);
    worldMapGearMode = 1;
    worldmapExitVar0 = 0;
    allowed(0);
    worldmapExitVar0 = -1;
    worldmapExitVar1 = 0;
    allowed(0);
    worldmapExitVar1 = -1;
    worldmapFadeRunning = 1;
    allowed(0);
    worldmapFadeRunning = 0;
    allowed(1);

    for (mode = 1; mode <= 3; mode += 2) {
        online = 1;
        allowed(0);
        online = 0;
        script.count = 1;
        allowed(0);
        script.count = 0;
        replayScript.count = 1;
        allowed(0);
        replayScript.count = 0;
        pcTransitionMenu(1);
        allowed(0);
        pcTransitionMenu(0);
        allowed(1);
    }
    mode = 1;
}

static void lifetime(void) {
    u8 entry = 0;
    menuShortcutAsk(0);
    menuShortcutAsk(7);
    EXPECT(!menuShortcutPress() && !pcMenuShortcutTake(&entry));

    /* The real setup exchanges Triangle and Square. JP ignores that table. */
    dpadButtonMapping[2] = 3;
    dpadButtonMapping[3] = 2;
    menuShortcutAsk(4);
#if VERSION_JP
    EXPECT(menuShortcutPress() == 0x10);
#else
    EXPECT(menuShortcutPress() == 0x80);
#endif
    dpadButtonMapping[2] = 2;
    dpadButtonMapping[3] = 3;
    online = 1;
    EXPECT(!menuShortcutPress());
    online = 0;
    EXPECT(!pcMenuShortcutTake(&entry));

    menuShortcutAsk(4);
    script.count = 1;
    EXPECT(!pcMenuShortcutTake(&entry));
    script.count = 0;
    EXPECT(!menuShortcutPress());

    menuShortcutAsk(4);
    for (int i = 0; i < 60; i++) EXPECT(menuShortcutPress() == (i < 6 ? 0x10 : 0));
    EXPECT(!pcMenuShortcutTake(&entry) && entry == 0);

    menuShortcutAsk(5);
    for (int i = 0; i < 59; i++) menuShortcutPress();
    pcTransitionMenu(1);
    for (int i = 0; i < 600; i++) EXPECT(!menuShortcutPress());
    EXPECT(pcMenuShortcutTake(&entry) && entry == 5);
    EXPECT(!pcMenuShortcutTake(&entry));
    pcTransitionMenu(0);

    menuShortcutAsk(6);
    pcTransitionMenu(1);
    pcTransitionMenu(0);
    EXPECT(!menuShortcutPress() && !pcMenuShortcutTake(&entry));

    menuShortcutAsk(3);
    watchSquare(BTN_SELECT | BTN_SQUARE);
    XgState state = {0};
    padStateIo(&state);
    EXPECT(menuShortcutPress() == 0x10); /* saving leaves the press alone */
    EXPECT(pcPadMenuSquare() == -1);
    state.loading = 1;
    padStateIo(&state);
    EXPECT(!menuShortcutPress() && !pcMenuShortcutTake(&entry));
    EXPECT(pcPadMenuSquare() == (padJapaneseControls() ? 6 : 7));
    watchSquare(BTN_SELECT | BTN_SQUARE); /* a new press, even if held at load */
    EXPECT(pcPadMenuSquare() == -1);
    watchSquare(0);
    watchSquare(BTN_SQUARE);
    EXPECT(pcPadMenuSquare() == (padJapaneseControls() ? 6 : 7));
    watchSquare(0);
}

static void queuedPress(u16 held, u16 pressed, u16 expected) {
    newPadButtonForScripts = held;
    newPadButtonForDialogs = newPadButtonForDialogs2 = newPadButtonForField = pressed;
    saveInputs();
    EXPECT(loadInputFromVSyncBuffer() == 1);
    EXPECT(newPadButtonForDialogs == expected);
    EXPECT(newPadButtonForScripts == held && newPadButtonForField == pressed && newPadButtonForDialogs2 == pressed);
}

int main(void) {
    gates();
    lifetime();
    for (int entry = 1; entry <= 6; entry++) runMenu(entry, 1);
    mode = 3;
    runMenu(0, 1);
    runMenu(2, 0);
    runMenu(2, 1);

    /* A fresh process knows about Select only from the queued sample. */
    dpadButtonMapping[2] = 3;
    dpadButtonMapping[3] = 2;
    for (swapControls = 0; swapControls <= 1; ++swapControls) {
        u16 square = padJapaneseControls() ? 0x80 : 0x10;
        queuedPress(0x100 | square, 0x100 | square, 0x100);
        queuedPress(0x190, 0x90, square ^ 0x90);
        queuedPress(square, square, square);
        inMenu = 0;
        queuedPress(0x100 | square, square, square);
        inMenu = 1;
        comfort = 0;
        queuedPress(0x100 | square, square, square);
        comfort = 1;
    }
    printf("menushortcut: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
