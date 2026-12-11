#include <stdlib.h>

#include "menu/menu.h"

void updateMenuInput(void);

static MenuContext menuContext;
MenuContext* gMenuContext = &menuContext;
s32 g_playTimeInVsync;
u16 newPadButtonForField;
u16 newPadButtonForDialogs;

static struct {
    u16 field;
    u16 dialogs;
    int pending;
} padFrame;

s32 isControllerConnected(s32 port) { return port == 0; }
s32 getInputOverflowed(void) { return 0; }
void resetInputs(void) { abort(); }
void pauseMusic(void) { abort(); }
void resumeMusic(void) { abort(); }
void playSoundEffect(s32 effect) { abort(); }

s32 loadInputFromVSyncBuffer(void) {
    if (!padFrame.pending) {
        return 0;
    }
    padFrame.pending = 0;
    newPadButtonForField = padFrame.field;
    newPadButtonForDialogs = padFrame.dialogs;
    return 1;
}

static int checks;
static const char* caseName;
#define CHECK_CONTEXT fprintf(stderr, "%s: ", caseName)
#include "test/check.h"

int main(void) {
    static const struct {
        const char* name;
        u16 field;
        u16 dialogs;
        u8 button;
    } cases[] = {
        { "dialog 0020", 0, 0x0020, 4 },
        { "Cancel", 0, 0x0040, 5 },
        { "Start", 0, 0x0800, 11 },
        { "dialog 0008", 0, 0x0008, 9 },
        { "dialog 0004", 0, 0x0004, 10 },
        { "field 2000", 0x2000, 0, 0 },
        { "field 4000", 0x4000, 0, 1 },
        { "field 8000", 0x8000, 0, 2 },
        { "field 1000", 0x1000, 0, 3 },
        { "Cancel before Start", 0, 0x0840, 5 },
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        caseName = cases[i].name;
        padFrame.field = cases[i].field;
        padFrame.dialogs = cases[i].dialogs;
        padFrame.pending = 1;
        updateMenuInput();
        CHECK(menuContext.m325_menuButton == cases[i].button);
        CHECK(!padFrame.pending);
    }

    caseName = "empty queue after Cancel and Start";
    updateMenuInput();
    CHECK(menuContext.m325_menuButton == 8);

    printf("name entry input: %d checks passed\n", checks);
    return 0;
}
