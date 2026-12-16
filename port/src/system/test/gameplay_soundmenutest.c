#include <stdlib.h>
#include <string.h>

#include "menu/menu.h"
#include "pc_state.h"

enum { DOWN = 1, UP = 3, CONFIRM = 4, CANCEL = 5, SOUND_ROWS = 3 };

static MenuContext menu;
static MenuContext_33C drawFlags;
MenuContext* gMenuContext = &menu;
u8 soundMenuConfig[4];
s32 soundMenuTable0[4];
s32 infocardNameU[19];

static const struct {
    const char* name;
    s32 initialMode;
    size_t inputCount;
    u8 inputs[2];
    size_t refreshCount;
    u8 rows[2];
    int modeCalls;
    s32 appliedMode;
} cases[] = {
    { "mode 0 confirms on row 0", 0, 1, { CONFIRM }, 1, { 0 }, 1, 0 },
    { "mode 1 confirms on row 2", 1, 1, { CONFIRM }, 1, { 2 }, 1, 1 },
    { "mode 2 confirms on row 1", 2, 1, { CONFIRM }, 1, { 1 }, 1, 2 },
    { "top to bottom wrap and confirm", 0, 2, { DOWN, CONFIRM }, 2, { 0, 2 }, 1, 1 },
    { "bottom to top wrap and confirm", 1, 2, { UP, CONFIRM }, 2, { 2, 0 }, 1, 0 },
    { "cancel after moving to row 1", 0, 2, { UP, CANCEL }, 2, { 0, 1 }, 0, -1 },
};

static size_t scenario;
static size_t nextInput;
static size_t refreshCount;
static u8 refreshedRows[2];
static int modeCalls;
static s32 appliedMode;
static int checks;
#define CHECK_CONTEXT fprintf(stderr, "%s: ", cases[scenario].name)
#include "test/check.h"

void menuDraw(void) {
    if (nextInput == cases[scenario].inputCount) {
        fprintf(stderr, "%s: menu did not exit after the last input\n", cases[scenario].name);
        exit(EXIT_FAILURE);
    }
    menu.m325_menuButton = cases[scenario].inputs[nextInput++];
}

void j_setupMenuContext4E0(u8 count, MenuContext_4E0* labels, void* config, u8* flags) {
    menu.m33A_numMenuEntries = SOUND_ROWS;
}

void processLoadSaveMenuSub3(u8 row) {}

void updateMenuSelection2(s32 count, MenuContext_4E0* labels, void* unused,
                          s32* xOffsets, u8* flags, u8 sel, u8 base, u8 mode) {
    if (refreshCount == sizeof(refreshedRows) / sizeof(refreshedRows[0])) {
        fprintf(stderr, "%s: unexpected selection refresh\n", cases[scenario].name);
        exit(EXIT_FAILURE);
    }
    refreshedRows[refreshCount++] = sel;
}

void processLoadSaveMenuSub8(u8 row) {}
void countField33C_C(u8 count, u8* flags) { memset(flags, 0, count); }
s32 processSoundMenuSub0(void) { return cases[scenario].initialMode; }

void changeSoundOption(s32 mode) {
    modeCalls++;
    appliedMode = mode;
}

/* Each script enters a fresh submenu with no save or resume in progress. */
s32 pcResumeMenu(void) { return 0; }
void pcMenuKeep(s32 sub, s32 count, ...) {}
s32 pcMenuSafeId(s32 sub) { return sub; }
void pcSafePoint(s32 where) {}
void pcMenuTake(s32 sub, s32 count, ...) { abort(); }
void pcResumeDone(void) { abort(); }

int main(void) {
    for (scenario = 0; scenario < sizeof(cases) / sizeof(cases[0]); scenario++) {
        memset(&menu, 0, sizeof(menu));
        memset(&drawFlags, 0, sizeof(drawFlags));
        menu.m33C_drawFlags = &drawFlags;
        drawFlags.m4_drawCursor = 1;
        drawFlags.m3_drawSelectionBox = 1;
        memset(drawFlags.m5C_drawSoundMenuLabels, 1, sizeof(drawFlags.m5C_drawSoundMenuLabels));
        nextInput = 0;
        refreshCount = 0;
        modeCalls = 0;
        appliedMode = -1;

        CHECK(processSoundMenu() == 1);
        CHECK(nextInput == cases[scenario].inputCount);
        CHECK(refreshCount == cases[scenario].refreshCount);
        for (size_t i = 0; i < refreshCount; i++) {
            CHECK(refreshedRows[i] == cases[scenario].rows[i]);
        }
        CHECK(modeCalls == cases[scenario].modeCalls);
        CHECK(appliedMode == cases[scenario].appliedMode);
        CHECK(drawFlags.m4_drawCursor == 0);
        CHECK(drawFlags.m3_drawSelectionBox == 0);
        for (size_t i = 0; i < sizeof(drawFlags.m5C_drawSoundMenuLabels); i++) {
            CHECK(drawFlags.m5C_drawSoundMenuLabels[i] == 0);
        }
    }

    printf("sound submenu: %d checks passed\n", checks);
    return 0;
}
