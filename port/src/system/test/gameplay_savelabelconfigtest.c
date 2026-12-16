#include "menu/menu.h"

static MenuContext menu;
static MenuContext_33C drawFlags;
MenuContext* gMenuContext = &menu;
u8 menuToEnter;
u8 menuConfigDefault[1] = { 0 };
u8 menuConfig2[1] = { 2 };

static struct LabelInitCall {
    int calls;
    u8 count;
    MenuContext_4E0* labels;
    void* config;
    u8* flags;
} labelInit;

static int checks;
#define CHECK_CONTEXT fprintf(stderr, "mode %u: ", (unsigned)menuToEnter)
#include "test/check.h"

void j_setupMenuContext4E0(u8 count, MenuContext_4E0* labels, void* config, u8* flags) {
    labelInit.calls++;
    labelInit.count = count;
    labelInit.labels = labels;
    labelInit.config = config;
    labelInit.flags = flags;
}

int main(void) {
    static const struct {
        u8 mode;
        u8* config;
    } cases[] = {
        { 0, menuConfigDefault },
        { 2, menuConfig2 },
        { 3, menuConfigDefault },
    };

    menu.m33C_drawFlags = &drawFlags;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        labelInit = (struct LabelInitCall){ 0 };
        menuToEnter = cases[i].mode;
        processLoadSaveMenuSub0();

        CHECK(labelInit.calls == 1);
        CHECK(labelInit.count == 6);
        CHECK(labelInit.labels == menu.mDE0_saveMenuLabels);
        CHECK(labelInit.config == cases[i].config);
        CHECK(labelInit.flags == drawFlags.m1A_drawSaveMenuLabels);
    }

    printf("save submenu label configuration: %d checks passed\n", checks);
    return 0;
}
