/* Native main menu setup, status refresh, info card slides, the load/save message box,
 * scroll bar thumb and switch arrows. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "main/dialog.h"
#include "main/game_state.h"
#include "main/memory.h"
#include "menu/menu.h"
#include "pc_retail_heap.h"
#include "pc_state.h"

enum { DRAW_COUNT = 22 };

static MenuContext menu;
MenuContext* gMenuContext = &menu;
static MenuContext_33C drawFlags;
GameState gameState;
u8 menuToEnter;
u32 mainMenuConfig[8][2];
u8 mainMenuConfig2[8];
u16 textSpriteMode0, textSpriteMode1;

static const char* scenario;
static const u8 party[] = { 2, 255, 5 };
static int draws, refreshes[3], labelShows, labelHides, sounds, goldUpdates;
static u8 lastSound;

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "%s, line %d: %s\n", scenario, __LINE__, #condition); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

enum { MESSAGE_ID = 17, OPEN_DRAWS = 3 };
static const u8 widths[] = { 11, 23, 37 };
static u8 messageText[3][2] = { { 'A' }, { 'B' }, { 'C' } };

enum MessageOp {
    OPEN_BOX, DRAW, ALLOC_LINE, ALLOC_IMAGE, LOOKUP, RENDER, UPLOAD, SYNC, RELEASE, CLOSE_BOX
};
typedef struct {
    enum MessageOp op;
    void* data;
    u8 textEnabled;
} MessageEvent;

static struct MessageFixture {
    int drawLimit;
    MenuContext_380 anim;
    u8 bundle[1];
    u16* lineImages[4];
    int renders, uploads;
    MessageEvent events[32];
    size_t count, next;
} box;

static struct ThumbFixture {
    int active, fresh;
    int allocations, glyphs, releases;
    int fontTokens[2];
    MenuContext_43C* storage;
    s32 x, y, buffer;
} thumb;

static struct ArrowFixture {
    int active, allocations, glyphs;
    int fontToken;
    MenuContext_440* storage;
    u8 which;
    s32 buffer;
} arrows;

enum MainMenuOp {
    REQUEST_BOX, REQUEST_ANIM, SETUP_BOX, PLAY_SOUND, RENDER_NAME, CONFIGURE_MENU, INIT_PLAYTIME
};
typedef struct {
    enum MainMenuOp op;
    u8 id, position;
} MainMenuEvent;

static struct MainMenuFixture {
    int active, allocations;
    void* storage[4];
    MainMenuEvent events[16];
    size_t count, next;
} mainMenu;

enum StatusOp { STATUS_SUB0, STATUS_SUB1, STATUS_DRAW, STATUS_SUB2, STATUS_EQUIP_NAMES };
typedef struct {
    enum StatusOp op;
    u8 args[4];
} StatusEvent;

static struct StatusFixture {
    int active;
    StatusEvent events[6];
    size_t count;
} status;

static void recordStatusEvent(StatusEvent event) {
    CHECK(status.active);
    CHECK(status.count < sizeof(status.events) / sizeof(status.events[0]));
    status.events[status.count++] = event;
}

void setupStatusMenuForCharacter3Sub0(u8 slot, u8 isGear) {
    recordStatusEvent((StatusEvent){ STATUS_SUB0, { slot, isGear } });
}

void setupStatusMenuForCharacter3Sub1(u8 slot, u8 show, u8 onGear) {
    recordStatusEvent((StatusEvent){ STATUS_SUB1, { slot, show, onGear } });
}

void setupStatusMenuForCharacter3Sub2(u8 slot, u8 alt, u8 compare, u8 hidden) {
    recordStatusEvent((StatusEvent){ STATUS_SUB2, { slot, alt, compare, hidden } });
}

void setupStatusScreenEquipNames(u8 slot, u8 mode, u8 compare, u8 isGear) {
    recordStatusEvent((StatusEvent){ STATUS_EQUIP_NAMES, { slot, mode, compare, isGear } });
}

static void recordMainEvent(enum MainMenuOp op, u8 id, u8 position) {
    CHECK(mainMenu.active);
    CHECK(mainMenu.count < sizeof(mainMenu.events) / sizeof(mainMenu.events[0]));
    mainMenu.events[mainMenu.count++] = (MainMenuEvent){ op, id, position };
}

static void expectMainEvent(enum MainMenuOp op, u8 id, u8 position) {
    CHECK(mainMenu.next < mainMenu.count);
    const MainMenuEvent* event = &mainMenu.events[mainMenu.next++];
    CHECK(event->op == op);
    CHECK(event->id == id);
    CHECK(event->position == position);
}

static void recordEvent(enum MessageOp op, void* data) {
    CHECK(box.count < sizeof(box.events) / sizeof(box.events[0]));
    box.events[box.count++] = (MessageEvent){ op, data, drawFlags.m2E_drawCheckingMemorycardText };
}

static u8 expectEvent(enum MessageOp op, void* data) {
    CHECK(box.next < box.count);
    const MessageEvent* event = &box.events[box.next++];
    CHECK(event->op == op);
    CHECK(event->data == data);
    return event->textEnabled;
}

void __wrap_menuDraw(void) {
    if (status.active) {
        recordStatusEvent((StatusEvent){ .op = STATUS_DRAW });
        return;
    }
    /* Bound the test even if an animation stops advancing. */
    if (!box.drawLimit) {
        CHECK(++draws <= DRAW_COUNT);
        return;
    }
    CHECK(++draws <= box.drawLimit);
    recordEvent(DRAW, NULL);
    if (draws == OPEN_DRAWS) {
        box.anim.m11_done = 1;
        drawFlags.m20_menuBoxEnabled[2] = 1;
    }
}

void iniMenuContext364And380(u8 index, u16 x, u16 y, u16 width, u16 height, u8 animate,
                             u8 transformDisabled, s32 arg7, u8 arg8) {
    CHECK(index == 2 && animate);
    recordEvent(OPEN_BOX, NULL);
    box.anim = (MenuContext_380){ .m10_boxIndex = index, .m11_done = 0 };
    menu.m380_menuBoxAnims[index] = &box.anim;
}

void processLoadSaveMenuSub7Sub0(u8 index) {
    CHECK(index == 2);
    recordEvent(CLOSE_BOX, NULL);
    drawFlags.m20_menuBoxEnabled[index] = 0;
}

s32 pcHeapRequest(s32 nativeSize, s32 retailSize) {
    if (mainMenu.active) {
        CHECK(nativeSize == (s32)sizeof(MenuContext_364));
        CHECK(retailSize == 0x720);
        recordMainEvent(REQUEST_BOX, 0, 0);
    }
    return nativeSize;
}

s32 pcHeapRequestBytes(s32 size) {
    CHECK(size == (s32)sizeof(MenuContext_380));
    recordMainEvent(REQUEST_ANIM, 0, 0);
    return size;
}

s32 pcHeapRequestType(const char* name, s32 size) { return size; }

static void* recordAllocation(enum MessageOp op, s32 size) {
    CHECK(box.anim.m11_done);
    CHECK(size > 0);
    void* storage = calloc(1, (size_t)size);
    CHECK(storage != NULL);
    recordEvent(op, storage);
    return storage;
}

void* allocateHeap(s32 size, s32 flags) {
    if (mainMenu.active) {
        int i = mainMenu.allocations++;
        CHECK(i < 4 && flags == 0);
        CHECK(size == (s32)((i & 1) ? sizeof(MenuContext_380) : sizeof(MenuContext_364)));
        void* storage = malloc((size_t)size);
        CHECK(storage != NULL);
        for (int j = 0; j < i; j++) CHECK(storage != mainMenu.storage[j]);
        memset(storage, 0xA5, (size_t)size);
        mainMenu.storage[i] = storage;
        return storage;
    }
    if (thumb.active) {
        CHECK(size == (s32)sizeof(MenuContext_43C) && flags == 0);
        thumb.allocations++;
        thumb.storage = malloc((size_t)size);
        CHECK(thumb.storage != NULL);
        memset(thumb.storage, 0xA5, (size_t)size);
        thumb.fresh = 1;
        return thumb.storage;
    }
    if (arrows.active) {
        CHECK(size == (s32)sizeof(MenuContext_440));
        CHECK(++arrows.allocations == 1);
        arrows.storage = malloc((size_t)size);
        CHECK(arrows.storage != NULL);
        memset(arrows.storage, 0xA5, (size_t)size);
        return arrows.storage;
    }
    CHECK(size == (s32)sizeof(MenuContext_4E0));
    return recordAllocation(ALLOC_LINE, size);
}

void* pcAllocTextImage(s32 size) {
    return recordAllocation(ALLOC_IMAGE, size);
}

/* Keep released storage alive until teardown so its address cannot be reused. */
s32 freeHeap(void* storage) {
    if (thumb.active) {
        CHECK(++thumb.releases == 1);
        CHECK(storage == thumb.storage);
        CHECK(drawFlags.m49_draw43C == 0);
        return 0;
    }
    int known = 0;
    for (size_t i = 0; i < box.count; i++) {
        const MessageEvent* event = &box.events[i];
        if (event->data != storage) continue;
        CHECK(event->op != RELEASE);
        if (event->op == ALLOC_LINE || event->op == ALLOC_IMAGE) known = 1;
    }
    CHECK(known);
    recordEvent(RELEASE, storage);
    return 0;
}

u8* getDialogParamPointer(u8* data, s32 id) {
    CHECK(data == box.bundle);
    CHECK(id >= MESSAGE_ID && id < MESSAGE_ID + 3);
    u8* text = messageText[id - MESSAGE_ID];
    recordEvent(LOOKUP, text);
    return text;
}

s32 renderString(u8* text, u16* image, s16 width, s32 odd) {
    int i = box.renders++;
    CHECK(i < 3);
    CHECK(text == messageText[i]);
    CHECK(menu.m1DE0_messageLines[i] != NULL);
    CHECK(image == menu.m1DE0_messageLines[i]->m78_imageData);
    CHECK(odd == (i & 1));
    recordEvent(RENDER, image);
    return widths[i];
}

void LoadImage(RECT* rect, void* data) {
    CHECK(box.uploads < 2);
    MenuContext_4E0* line = menu.m1DE0_messageLines[2 * box.uploads++];
    CHECK(line != NULL);
    CHECK(rect == &line->m70_rect);
    CHECK(data == line->m78_imageData);
    recordEvent(UPLOAD, data);
}

s32 DrawSync(s32 mode) {
    CHECK(mode == 0);
    /* Capture both members of each pair while the images are still live. */
    for (int i = 0; i < 4; i++) {
        CHECK(menu.m1DE0_messageLines[i] != NULL);
        box.lineImages[i] = menu.m1DE0_messageLines[i]->m78_imageData;
    }
    recordEvent(SYNC, NULL);
    return 0;
}

void initMemoryCardTransparentPoly(POLY_FT4* poly) {}
void SetSemiTrans(void* poly, s32 enabled) {}
u16 GetTPage(s32 type, s32 blend, s32 x, s32 y) { return 0; }
void setupMenuPolyFT4(POLY_FT4* poly, u16 x, u16 y, u8 u, u8 v, u16 w, u16 h) {}

void __wrap_updateCharacterInfoCard(u8 slot, u8 characterId) {
    CHECK(slot < 3);
    CHECK(characterId == party[slot]);
    refreshes[slot]++;
}

void __wrap_j_setupMenuContext4E0(u8 count, MenuContext_4E0* labels, void* config, u8* flags) {
    CHECK(count == 8);
    CHECK(labels == menu.m6E0_mainMenuLabels);
    CHECK(config == mainMenuConfig2);
    CHECK(flags == drawFlags.mC_drawMainMenuLabels);
    labelShows++;
}

void __wrap_countField33C_C(u8 count, u8* flags) {
    CHECK(count == 8);
    CHECK(flags == drawFlags.mC_drawMainMenuLabels);
    labelHides++;
}

void __wrap_playMenuSoundEffect(u8 sound) {
    if (mainMenu.active) recordMainEvent(PLAY_SOUND, sound, 0);
    sounds++;
    lastSound = sound;
}

void __wrap_updateGoldDisplay(void) {
    goldUpdates++;
}

static void resetFixture(const char* name) {
    scenario = name;
    box = (struct MessageFixture){ 0 };
    thumb = (struct ThumbFixture){ 0 };
    arrows = (struct ArrowFixture){ 0 };
    mainMenu = (struct MainMenuFixture){ 0 };
    status = (struct StatusFixture){ 0 };
    menuToEnter = 0;
    memset(&gameState, 0, sizeof(gameState));
    menu = (MenuContext){ .m33C_drawFlags = &drawFlags };
    drawFlags = (MenuContext_33C){ 0 };
    draws = labelShows = labelHides = sounds = goldUpdates = 0;
    lastSound = 0;
    for (int slot = 0; slot < 3; slot++) {
        drawFlags.m30_partyMemberId[slot] = party[slot];
        refreshes[slot] = 0;
    }
}

static void checkCalls(int occupiedRefreshes, int show) {
    CHECK(draws == DRAW_COUNT);
    CHECK(refreshes[0] == occupiedRefreshes);
    CHECK(refreshes[1] == 0);
    CHECK(refreshes[2] == occupiedRefreshes);
    CHECK(labelShows == show);
    CHECK(labelHides == !show);
}

static void checkBytes(const void* storage, size_t size, u8 value) {
    const u8* bytes = storage;
    for (size_t i = 0; i < size; i++) CHECK(bytes[i] == value);
}

void __wrap_setupMenuContext364(u8 index) {
    recordMainEvent(SETUP_BOX, index, 0);
    CHECK(index < 2);
    CHECK(mainMenu.allocations == 2 * (index + 1));
    CHECK(menu.m364_menuBoxes[index] == mainMenu.storage[2 * index]);
    CHECK(menu.m380_menuBoxAnims[index] == mainMenu.storage[2 * index + 1]);
    checkBytes(menu.m364_menuBoxes[index], sizeof(MenuContext_364), 0);
    checkBytes(menu.m380_menuBoxAnims[index], sizeof(MenuContext_380), 0);
}

void renderCharacterNameInVram(u8 id, u8 position) {
    recordMainEvent(RENDER_NAME, id, position);
}

void setupMainMenuWithConfig(s32 count, u32 (*config)[2]) {
    CHECK(count == 8 && config == mainMenuConfig);
    CHECK(labelShows == 0 && draws == 0);
    recordMainEvent(CONFIGURE_MENU, 0, 0);
}

static void checkMainMenuSlide(void) {
    checkCalls(22, 1);
    CHECK(goldUpdates == 1);
}

void initMenuForPlaytime(void) {
    /* The real info card slide must have finished, including its final draw. */
    checkMainMenuSlide();
    recordMainEvent(INIT_PLAYTIME, 0, 0);
}

static void testMainMenu(const char* name, u8 entry) {
    MenuContext_364 boxes[2];
    MenuContext_380 anims[2];
    resetFixture(name);
    mainMenu.active = 1;
    menuToEnter = entry;
    /* Slots 0 and 1 are not party IDs. A slot lookup must give the wrong gear. */
    gameState.m26C_party[0].mA0_gearNum = 7;
    gameState.m26C_party[1].mA0_gearNum = 8;
    gameState.m26C_party[2].mA0_gearNum = 3;
    gameState.m26C_party[5].mA0_gearNum = 0xFF;
    if (entry) {
        for (int i = 0; i < 2; i++) {
            memset(&boxes[i], 0xA0 + i, sizeof(boxes[i]));
            memset(&anims[i], 0xB0 + i, sizeof(anims[i]));
            menu.m364_menuBoxes[i] = &boxes[i];
            menu.m380_menuBoxAnims[i] = &anims[i];
        }
    }
    setupMenu0();

    if (entry == 0) {
        CHECK(mainMenu.allocations == 4);
        for (int i = 0; i < 2; i++) {
            expectMainEvent(REQUEST_BOX, 0, 0);
            expectMainEvent(REQUEST_ANIM, 0, 0);
            expectMainEvent(SETUP_BOX, i, 0);
            CHECK(menu.m364_menuBoxes[i] == mainMenu.storage[2 * i]);
            CHECK(menu.m380_menuBoxAnims[i] == mainMenu.storage[2 * i + 1]);
        }
        expectMainEvent(PLAY_SOUND, 0x5E, 0);
    } else {
        CHECK(mainMenu.allocations == 0);
        for (int i = 0; i < 2; i++) {
            CHECK(menu.m364_menuBoxes[i] == &boxes[i]);
            CHECK(menu.m380_menuBoxAnims[i] == &anims[i]);
            checkBytes(&boxes[i], sizeof(boxes[i]), 0xA0 + i);
            checkBytes(&anims[i], sizeof(anims[i]), 0xB0 + i);
        }
    }
    expectMainEvent(RENDER_NAME, 2, 0);
    expectMainEvent(RENDER_NAME, 14, 6);
    expectMainEvent(RENDER_NAME, 5, 4);
    expectMainEvent(RENDER_NAME, 255, 10);
    expectMainEvent(CONFIGURE_MENU, 0, 0);
    expectMainEvent(PLAY_SOUND, 0x5D, 0);
    expectMainEvent(INIT_PLAYTIME, 0, 0);
    CHECK(mainMenu.next == mainMenu.count);
    checkMainMenuSlide(); /* No further card calls after playtime. */

    for (int i = 0; i < mainMenu.allocations; i++) free(mainMenu.storage[i]);
    resetFixture(NULL);
}

static void testStatusRefresh(const char* name, u8 display, u8 onGear) {
    const u8 slot = 2;
    const StatusEvent expected[] = {
        { STATUS_SUB0, { slot, display } },
        { STATUS_SUB1, { slot, display, onGear } },
        { .op = STATUS_DRAW },
        { STATUS_SUB2, { slot, 0, 0, display } },
        { .op = STATUS_DRAW },
        { STATUS_EQUIP_NAMES, { slot, 0, 0, display } },
    };
    resetFixture(name);
    /* A member ID lookup would read slot 1's opposite gear flag. */
    drawFlags.m30_partyMemberId[slot] = 1;
    gameState.m22B1_isOnGear[0] = !onGear;
    gameState.m22B1_isOnGear[1] = !onGear;
    gameState.m22B1_isOnGear[slot] = onGear;

    status.active = 1;
    setupStatusMenuForCharacter3(slot, display);
    status.active = 0;

    CHECK(status.count == sizeof(expected) / sizeof(expected[0]));
    for (size_t i = 0; i < status.count; i++) {
        const StatusEvent* event = &status.events[i];
        CHECK(event->op == expected[i].op);
        CHECK(memcmp(event->args, expected[i].args, sizeof(event->args)) == 0);
    }
}

static void testShow(void) {
    static const s32 start[][2] = { { 96, 6 }, { 104, 62 }, { 112, 118 } };
    resetFixture("show with gold");
    processLoadSaveMenuSub2(1, 0);

    checkCalls(22, 1);
    for (int slot = 0; slot < 3; slot++) {
        const MenuContextSub0* animation = &menu.m0_infoCardAnimations[slot];
        CHECK(animation->m0_startX == start[slot][0]);
        CHECK(animation->m8_startY == start[slot][1]);
        CHECK(animation->m18_XOffset == 0);
        CHECK(animation->m1C_YOffset == 0);
    }
    CHECK(sounds == 1);
    CHECK(lastSound == 0x5D);
    CHECK(goldUpdates == 1);
    CHECK(drawFlags.m6_drawPlayTime == 1);
    CHECK(drawFlags.m20_menuBoxEnabled[1] == 1);
}

static void testHide(const char* name, u8 hideGold) {
    resetFixture(name);
    for (int slot = 0; slot < 3; slot++) {
        drawFlags.m0_isInfoCardEnabled[slot] = 1;
    }
    drawFlags.m20_menuBoxEnabled[0] = 1;
    drawFlags.m5_drawGold = 1;
    processLoadSaveMenuSub2(0, hideGold);

    checkCalls(21, 0);
    for (int slot = 0; slot < 3; slot++) {
        CHECK(drawFlags.m0_isInfoCardEnabled[slot] == 0);
    }
    CHECK(goldUpdates == 0);
    CHECK(drawFlags.m20_menuBoxEnabled[0] == hideGold);
    CHECK(drawFlags.m5_drawGold == hideGold);
}

static void finishMessageCase(void) {
    CHECK(box.next == box.count);
    for (size_t i = 0; i < box.count; i++) {
        const MessageEvent* event = &box.events[i];
        if (event->op == ALLOC_LINE || event->op == ALLOC_IMAGE) free(event->data);
    }
    resetFixture(NULL);
}

static void testMessageBox(void) {
    MenuContext_4E0* lines[4];
    resetFixture("open message box");
    box.drawLimit = OPEN_DRAWS + 2;
    menu.m2E0_textBundle = box.bundle;
    processLoadSaveMenuSub5(MESSAGE_ID);

    expectEvent(OPEN_BOX, NULL);
    for (int i = 0; i < OPEN_DRAWS; i++) {
        CHECK(expectEvent(DRAW, NULL) == 0);
    }
    for (int i = 0; i < 4; i++) {
        lines[i] = menu.m1DE0_messageLines[i];
        expectEvent(ALLOC_LINE, lines[i]);
        for (int j = 0; j < i; j++) CHECK(lines[i] != lines[j]);
        if (i & 1) {
            CHECK(box.lineImages[i] == box.lineImages[i - 1]);
        } else {
            expectEvent(ALLOC_IMAGE, box.lineImages[i]);
        }
    }
    CHECK(box.lineImages[0] != box.lineImages[2]);
    for (int i = 0; i < 3; i++) {
        expectEvent(LOOKUP, messageText[i]);
        expectEvent(RENDER, box.lineImages[i]);
        CHECK(lines[i]->m7E_stringWidth == widths[i]);
    }
    expectEvent(UPLOAD, box.lineImages[0]);
    expectEvent(UPLOAD, box.lineImages[2]);
    expectEvent(SYNC, NULL);
    expectEvent(RELEASE, box.lineImages[0]);
    expectEvent(RELEASE, box.lineImages[2]);
    CHECK(expectEvent(DRAW, NULL) == 1);
    CHECK(expectEvent(DRAW, NULL) == 1);
    CHECK(box.next == box.count);
    CHECK(drawFlags.m2E_drawCheckingMemorycardText == 1);

    scenario = "close enabled message box";
    CHECK(drawFlags.m20_menuBoxEnabled[2] == 1);
    box.drawLimit++;
    processLoadSaveMenuSub7();

    expectEvent(CLOSE_BOX, NULL);
    for (int i = 0; i < 4; i++) {
        CHECK(expectEvent(RELEASE, lines[i]) == 0);
    }
    CHECK(expectEvent(DRAW, NULL) == 0);
    CHECK(drawFlags.m2E_drawCheckingMemorycardText == 0);
    finishMessageCase();
}

static void testDisabledMessageBox(void) {
    MenuContext_4E0 lines[4] = { 0 };
    resetFixture("close disabled message box");
    box.drawLimit = 1;
    drawFlags.m2E_drawCheckingMemorycardText = 1;
    for (int i = 0; i < 4; i++) {
        menu.m1DE0_messageLines[i] = &lines[i];
    }
    processLoadSaveMenuSub7();

    CHECK(expectEvent(DRAW, NULL) == 1);
    CHECK(drawFlags.m20_menuBoxEnabled[2] == 0);
    CHECK(drawFlags.m2E_drawCheckingMemorycardText == 1);
    for (int i = 0; i < 4; i++) {
        CHECK(menu.m1DE0_messageLines[i] == &lines[i]);
    }
    finishMessageCase();
}

s32 statusMenuArrowX[] = { 29, 261 };
s32 statusMenuArrowY[] = { 19, 61, 103, 177 };

typedef struct {
    s16 x, y, width, height;
} ArrowQuad;

/* Each buffer has its own four synthetic glyph fragments. */
static const ArrowQuad arrowQuads[2][4] = {
    { { 41, 97, 5, 13 }, { 54, 101, 6, 14 }, { 235, 105, 7, 15 }, { 249, 109, 8, 16 } },
    { { 33, 163, 9, 17 }, { 48, 167, 10, 18 }, { 247, 171, 11, 19 }, { 263, 175, 12, 20 } },
};

s32 setupStringInPolyFT4(struct Font* font, s32 glyph, void* polys, s32 buffer, s16 x, s16 y, u16 scale) {
    if (thumb.active) {
        CHECK(thumb.storage != NULL && polys == thumb.storage);
        CHECK(font == (void*)&thumb.fontTokens[thumb.buffer]);
        CHECK(glyph == 0x107 && scale == 0x1000);
        CHECK(buffer == thumb.buffer);
        CHECK(x == thumb.x && y == thumb.y);
        if (thumb.fresh) {
            checkBytes(polys, sizeof(MenuContext_43C), 0);
            thumb.fresh = 0;
        }
        thumb.glyphs++;
        return 1;
    }
    CHECK(arrows.active && arrows.storage != NULL);
    if (arrows.glyphs == 0) {
        /* The native clear must reach both the polygons and the end of the block. */
        CHECK(arrows.storage->m0_polys[7].x0 == 0);
        CHECK(arrows.storage->m1C1[2] == 0);
    }
    int side = arrows.glyphs++ % 2;
    CHECK(font == (void*)&arrows.fontToken);
    CHECK(glyph == 0x164 + side);
    CHECK(polys == &arrows.storage->m0_polys[4 * side]);
    CHECK(x == statusMenuArrowX[side] && y == statusMenuArrowY[arrows.which]);
    CHECK(buffer == arrows.buffer && scale == 0x1000);

    POLY_FT4* base = polys;
    for (int q = 0; q < 2; q++) {
        int i = 2 * side + q;
        const ArrowQuad* quad = &arrowQuads[buffer][i];
        /* Only x1 and y3 give the intended width and height. */
        base[2 * q + buffer] = (POLY_FT4){
            .x0 = quad->x, .y0 = quad->y,
            .x1 = quad->x + quad->width, .y1 = quad->y + 1,
            .x2 = quad->x + 2, .y2 = quad->y + 3,
            .x3 = quad->x + 4, .y3 = quad->y + quad->height,
        };
        base[2 * q + (1 - buffer)] = (POLY_FT4){
            .x0 = 300 + i, .y0 = 200 + i, .x1 = 340, .y3 = 230,
        };
    }
    return 2;
}

static void checkThumbDraw(s32 x, s32 y, s32 height, s32 buffer) {
    int before = thumb.glyphs;
    thumb.x = x;
    thumb.y = y;
    thumb.buffer = buffer;
    menu.m2DC_font = &thumb.fontTokens[buffer];
    menu.m308_oddOrEven = buffer;
    setupScrollBarThumb(x, y, height);

    CHECK(thumb.glyphs == before + 1);
    CHECK(menu.m43C_scrollBarThumb == thumb.storage);
    CHECK(drawFlags.m49_draw43C == 1);
    CHECK(thumb.storage->m70_oddOrEven == buffer);
    const SVECTOR* v = thumb.storage->m50_vertex;
    for (int i = 0; i < 4; i++) {
        CHECK(v[i].vx == x - 0xA0 + ((i & 1) ? 8 : 0));
        CHECK(v[i].vy == y - 0x70 + ((i & 2) ? height : 0));
        CHECK(v[i].vz == 0);
    }
}

static void testScrollBarThumb(void) {
    resetFixture("new scroll bar thumb");
    thumb.active = 1;
    checkThumbDraw(237, 43, 31, 1);
    CHECK(thumb.allocations == 1);
    MenuContext_43C* first = menu.m43C_scrollBarThumb;

    scenario = "reuse scroll bar thumb";
    checkThumbDraw(129, 117, 13, 0);
    CHECK(thumb.allocations == 1);
    CHECK(menu.m43C_scrollBarThumb == first);
    CHECK(thumb.releases == 0);

    scenario = "release scroll bar thumb";
    freeScrollBarThumb();
    CHECK(thumb.releases == 1);
    CHECK(drawFlags.m49_draw43C == 0);
    CHECK(thumb.allocations == 1);

    scenario = "new scroll bar thumb after release";
    checkThumbDraw(211, 78, 25, 1);
    CHECK(thumb.allocations == 2);
    CHECK(menu.m43C_scrollBarThumb != first);

    free(first);
    free(thumb.storage);
    resetFixture(NULL);
}

static void startArrowCase(const char* name) {
    resetFixture(name);
    arrows.active = 1;
    menu.m2DC_font = &arrows.fontToken;
}

static void testNoArrows(const char* name, u8 mode, u8 members, u8 gears) {
    MenuContext_440 existing = { 0 };
    startArrowCase(name);
    menu.m32B_numPartyMembers = members;
    menu.m33B_numGears = gears;
    for (int shown = 0; shown <= 1; shown++) {
        MenuContext_440* prior = shown ? &existing : NULL;
        menu.m440_arrows = prior;
        drawFlags.m53_draw440 = drawFlags.m67_arrowsAllocated = shown;
        initStatusMenuSub1(2, mode);

        CHECK(arrows.allocations == 0 && arrows.glyphs == 0);
        CHECK(menu.m440_arrows == prior);
        CHECK(drawFlags.m53_draw440 == shown);
        CHECK(drawFlags.m67_arrowsAllocated == shown);
    }
    resetFixture(NULL);
}

static void checkArrowDraw(u8 which, u8 mode, s32 buffer) {
    int before = arrows.glyphs;
    arrows.which = which;
    arrows.buffer = buffer;
    menu.m308_oddOrEven = buffer;
    initStatusMenuSub1(which, mode);

    CHECK(arrows.allocations == 1);
    CHECK(menu.m440_arrows == arrows.storage);
    CHECK(arrows.glyphs == before + 2);
    CHECK(drawFlags.m53_draw440 == 1);
    CHECK(drawFlags.m67_arrowsAllocated == 1);
    CHECK(arrows.storage->m1C0_oddOrEven == buffer);
    for (int i = 0; i < 4; i++) {
        const ArrowQuad* quad = &arrowQuads[buffer][i];
        const SVECTOR* v = arrows.storage->m140_vertex[i];
        for (int j = 0; j < 4; j++) {
            CHECK(v[j].vx == quad->x - 0xA0 + ((j & 1) ? quad->width : 0));
            CHECK(v[j].vy == quad->y - 0x70 + ((j & 2) ? quad->height : 0));
            CHECK(v[j].vz == 0);
        }
    }
}

static void testSwitchArrows(void) {
    startArrowCase("party switch arrows");
    menu.m32B_numPartyMembers = 3;
    menu.m33B_numGears = 1;
    checkArrowDraw(3, 0, 1);

    scenario = "reuse switch arrows for gears";
    drawFlags.m53_draw440 = 0;
    menu.m32B_numPartyMembers = 1;
    menu.m33B_numGears = 3;
    checkArrowDraw(2, 1, 0);

    free(arrows.storage);
    resetFixture(NULL);
}

int main(void) {
    testMainMenu("main menu with new boxes", 0);
    testMainMenu("main menu with existing boxes", 1);
    testStatusRefresh("status display 0 on foot", 0, 0);
    testStatusRefresh("status display 0 on gear", 0, 1);
    testStatusRefresh("status display 1 on foot", 1, 0);
    testStatusRefresh("status display 1 on gear", 1, 1);
    testShow();
    testHide("hide and clear gold", 0);
    testHide("hide and keep gold", 1);
    testMessageBox();
    testDisabledMessageBox();
    testScrollBarThumb();
    testNoArrows("one party member", 0, 1, 3);
    testNoArrows("one gear", 1, 3, 1);
    testSwitchArrows();
    puts("menu info card state: 15 scenarios passed");
    return 0;
}
