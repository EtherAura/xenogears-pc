/* The second language's setting and controls, with a room window and a pack
 * that goes away and comes back. No game or display needed. */
#include <SDL3/SDL.h>
#include <string.h>

#include "common.h"
#include "battle/battle.h"
#include "field/field.h"
#include "pc_game.h"
#include "pc_wide.h"
#include "gpu/displayread.h"
#include "system/gametext.h"
#include "system/photo.h"
#include "system/secondtext.h"
#include "system/selectchord.h"
#include "system/settings.h"
#include "test/env.h"

static int checks;
#include "test/check.h"

DialogWindow gDialogWindows[4];
s16 dialogWindowVramRects[19 * 4];
s32 fieldMapNumber;
u16 fontPalettes[32];
sBattleVar0* battleVar0;
sBattleVar1* battleVar1;
DialogWindow18* battleEventVar1;
DialogWindow18 worldmapExitDialogWindow, worldmapInfoDialogWindow;
static int requests, notices, swaps, blocked, speed, locked, photos;
static const char* dialogue = "disc";
static int changed;
void gtLiveSwap(const void* window, int table, int line, const char* source, const char* printed) {
    if (window == &gDialogWindows[0].m18_text && table == SECOND_ROOM && line == 1 &&
        !strcmp(source, dialogue) && strcmp(source, printed)) changed++;
}
static const char* notice;
static char label[64];
static int menuImage, otherDiscs = 3;
static SecondReason reason;

int pcWideGetMode(void) { return PC_WIDE_FIELD; }
uint32_t hwVSyncCount(void) { return 0; }
s32 pcFieldDialogDx(s32 window) { (void)window; return 0; }
static int online;
int netplayActive(void) { return online; }
int pcMinigameMatch(int* terms) { (void)terms; return -1; }
int hwInWorld(void) { return 0; }
int photoActive(void) { return 0; }
int uiIsOpen(void) { return blocked; }
void photoWant(void) { photos++; }
extern unsigned photoPad(unsigned buttons);
void uiRequestSecondText(void) { requests++; }
int uiTextSwapBlocked(void) { return blocked; }
void uiTextLanguageName(char* out, int size) { snprintf(out, size, "English"); }
int gameTextSwapLanguage(const char* source) {
    if (locked) return 0;
    swaps++;
    const char* next = !strcmp(source, "disc") ? "disc" : "other";
    settingsSet("text_second", dialogue);
    dialogue = next;
    return 1;
}
int fieldSpeedChosen(void) { return speed; }
int fieldSpeedOnScreen(void) { return 1; }
void presentNotice(const char* fmt, ...) { notices++; notice = fmt; }
void presentNoticeValue(const char* fmt, const char* value, const char* why) {
    (void)why;
    snprintf(label, sizeof label, "%s", value);
    notices++;
    notice = fmt;
}
int gtCurrentDisc(void) { return 1; }
int gameTextOtherDiscs(void) { return otherDiscs; }

int gameTextSourceIs(int category, const char* source) {
    return !strcmp(category == GT_DIALOGUE ? dialogue : category == GT_MENUS && menuImage ? "image" : "disc", source);
}
int gameTextLineAt(const uint8_t* start, int* table) {
    (void)start;
    *table = SECOND_ROOM;
    return 1;
}
int gameTextWindowLine(const void* window, const uint8_t* start, int* table) {
    (void)window;
    return gameTextLineAt(start, table);
}
int gameTextWaits(const uint8_t* start, const uint8_t* at, int resting, int* before) {
    (void)start; (void)at; (void)resting;
    *before = 0;
    return 0;
}
int gameTextLinesUnder(const uint8_t* start, int rows, int last) {
    (void)start; (void)rows; (void)last;
    return 0;
}
const uint8_t* gameTextStartAround(const uint8_t* at, int resting) { (void)at; (void)resting; return NULL; }
const uint8_t* gameTextWindowStart(const void* window, int* age) {
    (void)window; (void)age;
    return NULL;
}
int gameTextSecondLine(const char* source, int disc, int room, int line, const SecondValues* values, SecondLine* out) {
    (void)source; (void)disc; (void)room; (void)line; (void)values;
    out->reason = reason;
    return 0;
}
int gameTextSecondTable(const char* source, int table, int line, const SecondValues* values, SecondLine* out) {
    (void)source; (void)table; (void)line; (void)values; (void)out;
    return 0;
}

void displayPlace(int* x, int* y) { *x = *y = 0; }

static unsigned live(unsigned buttons) {
    unsigned taken = photoPad(buttons);
    taken |= secondTextSwapPad(buttons & ~taken);
    taken |= secondTextPad(buttons & ~taken, 0);
    unsigned game = selectChordFilter(buttons);
    if (taken & 0x100) selectChordTaken();
    return game & ~taken;
}

static int swapping(void) {
    enum { SELECT = 0x100, TRIANGLE = 16, BOTH = SELECT | TRIANGLE, START = 0x800, CIRCLE = 32, R1 = 8, R2 = 2 };
    int lines = requests;
    settingsSet("text_second_key", "T");
    settingsSet("text_second_button", "R2");
    CHECK(secondTextReady());
    CHECK(!secondTextKey(SDL_SCANCODE_T, SDL_KMOD_RCTRL | SDL_KMOD_LSHIFT));
    CHECK(!secondTextKey(SDL_SCANCODE_T, SDL_KMOD_LCTRL | SDL_KMOD_GUI));
    CHECK(secondTextKey(SDL_SCANCODE_T, SDL_KMOD_LCTRL) && requests == lines && swaps == 1);
    CHECK(changed == 1);
    CHECK(!strcmp(dialogue, "other") && !strcmp(secondTextSource(), "disc") && !strcmp(notice, "Game text: %s"));
    CHECK(!strcmp(label, "English"));
    CHECK(secondTextKey(SDL_SCANCODE_T, 0) && requests == ++lines && swaps == 1);
    gDialogWindows[0].m40E_state = -1; /* no line needed */
    CHECK(!secondTextReady() && secondTextSwapButton() == BOTH);
    CHECK(live(SELECT) == 0 && live(BOTH) == 0 && live(BOTH) == 0 && swaps == 2);
    CHECK(live(TRIANGLE) == 0 && live(0) == 0 && live(0) == 0);
    CHECK(live(BOTH) == 0 && live(SELECT) == 0 && live(BOTH) == 0 && swaps == 4);
    CHECK(live(SELECT) == 0 && live(0) == 0 && !strcmp(dialogue, "disc"));
    CHECK(changed == 1); /* swaps between lines do not reuse an old window */
    for (int i = 0; i < 10; i++) CHECK(live(TRIANGLE) == TRIANGLE);
    CHECK(live(BOTH) == TRIANGLE && live(0) == SELECT && swaps == 4);
    for (int i = 1; i < 6; i++) CHECK(live(0) == SELECT);
    CHECK(live(SELECT) == 0);
    for (int i = 0; i < 6; i++) CHECK(live(0) == SELECT);
    CHECK(live(0) == 0);
    CHECK(live(START | BOTH) == (START | TRIANGLE) && live(BOTH) == TRIANGLE && live(0) == 0);
    blocked = 1; /* menu, backlog or second language open */
    CHECK(live(BOTH) == BOTH && live(0) == 0 && !secondTextKey(SDL_SCANCODE_T, SDL_KMOD_LCTRL));
    blocked = 0;
    locked = 1;
    CHECK(!live(BOTH) && !live(0) && !strcmp(notice, "Language settings are locked") && swaps == 4);
    locked = 0;
    otherDiscs = 0;
    secondTextRefresh();
    CHECK(live(BOTH) == BOTH && live(0) == 0 && !secondTextKey(SDL_SCANCODE_T, SDL_KMOD_LCTRL));
    otherDiscs = 3;
    settingsSet("text_second", "");
    CHECK(live(BOTH) == BOTH && live(0) == 0);
    speed = 1; /* another owner of Select must not take Triangle */
    CHECK(live(BOTH) == TRIANGLE && live(0) == 0);
    while (live(0)) {}
    settingsSet("text_second", "other");
    CHECK(!live(BOTH) && !live(SELECT | R1) && !live(R1) && !live(0) && swaps == 5);
    speed = 0;
    settingsSet("text_swap_key", "none");
    settingsSet("text_swap_button", "none");
    CHECK(live(BOTH) == BOTH && live(0) == 0 && !secondTextKey(SDL_SCANCODE_T, SDL_KMOD_RCTRL));
    settingsSet("text_swap_key", "Alt+G");
    settingsSet("text_swap_button", " r1 + Triangle ");
    CHECK(!live(R1 | TRIANGLE) && !live(R1) && !live(0) && swaps == 6);
    CHECK(secondTextKey(SDL_SCANCODE_G, SDL_KMOD_LALT) && swaps == 7);
    settingsSet("text_swap_key", "bad key");
    settingsSet("text_swap_button", "bad button");
    CHECK(secondTextSwapButton() == BOTH && !secondTextKey(SDL_SCANCODE_T, 0));
    CHECK(secondTextKey(SDL_SCANCODE_T, SDL_KMOD_LCTRL) && swaps == 8 && requests == lines);
    CHECK(gameControlParse("T", "triangle", "T", 2).button == 2); /* old bindings keep their syntax */
    settingsSet("text_swap_button", "select+r1+triangle");
    CHECK(live(BOTH) == TRIANGLE && live(0) == 0 && swaps == 8);
    while (live(0)) {}
    CHECK(live(SELECT | R1) == R1 && !live(BOTH | R1) && !live(0) && swaps == 9);
    settingsSet("text_swap_button", "select+triangle");
    gDialogWindows[0].m40E_state = 0;
    speed = 1;
    CHECK(secondTextReady() && !live(BOTH) && !live(SELECT | R2) && swaps == 10);
    CHECK(changed == 2);
    CHECK(!live(R2) && !live(0) && requests == lines);
    CHECK(!live(R2) && !live(0) && requests == lines + 1);
    /* Both controls on. With one Select hold, Triangle asks for no photo,
     * then Circle asks for just the photo. Circle first takes Select for
     * the photo, and Triangle cannot swap under it. */
    speed = 0;
    photoModeSet(1);
    CHECK(!live(SELECT) && !live(BOTH) && swaps == 11 && !photos);
    CHECK(!live(SELECT) && !live(SELECT | CIRCLE) && photos == 1 && swaps == 11);
    CHECK(!live(SELECT) && !live(0));
    CHECK(!live(SELECT) && !live(SELECT | CIRCLE) && photos == 2 && swaps == 11);
    CHECK(!live(SELECT) && live(BOTH) == TRIANGLE && photos == 2 && swaps == 11);
    CHECK(!live(0) && !live(0));
    CHECK(live(BOTH | CIRCLE) == TRIANGLE && photos == 3 && swaps == 11 && !live(0));
    photoModeSet(0);
    return 0;
}

int main(int argc, char** argv) {
    CHECK(argc == 2);
    CHECK(!testSetEnv("XG_SETTINGS", "none") && !testSetEnv("XG_PACK_DIR", argv[1]));
    u8 line[] = {0x41, 0};
    DialogWindow* w = &gDialogWindows[0];
    w->m412_onTop = 1;
    w->m18_text.m10_flags = 4;
    w->m18_text.mA_width1 = 20;
    w->m18_text.mC_height = 2;
    w->mAC_frame.m4_width = 120;
    w->mA8_dialogPointer = w->m18_text.m1C_currentStringToPrint = line;
    CHECK(!*secondTextSource() && !secondTextReady());
    CHECK(!secondTextKey(SDL_SCANCODE_T, 0));
    CHECK(!testSetEnv("XG_TEXT_SECOND", "other"));
    secondTextRefresh();
    CHECK(secondTextReady() && !strcmp(secondTextSource(), "other"));
    settingsSet("text_second", "disc"); /* a choice in F1 replaces the override */
    CHECK(!secondTextReady() && !secondTextKey(SDL_SCANCODE_T, 0));
    dialogue = "other";
    CHECK(secondTextReady() && !strcmp(secondTextSource(), "disc"));
    settingsSet("text_second", "other");
    CHECK(!secondTextReady());
    dialogue = "disc";
    CHECK(secondTextReady() && !strcmp(secondTextSource(), "other"));

    otherDiscs = 0;
    secondTextRefresh();
    CHECK(!secondTextReady() && !secondTextKey(SDL_SCANCODE_T, 0));
    otherDiscs = 1;
    secondTextRefresh();
    CHECK(secondTextReady());
    char path[4096];
    snprintf(path, sizeof path, "%s/example", argv[1]);
    CHECK(SDL_CreateDirectory(path));
    snprintf(path, sizeof path, "%s/example/pack.ini", argv[1]);
    const char pack[] = "name=Example\n";
    CHECK(SDL_SaveFile(path, pack, sizeof pack - 1));
    settingsSet("text_second", "pack:example");
    CHECK(secondTextReady());
    dialogue = "pack:example";
    CHECK(!secondTextReady());
    dialogue = "pack:another";
    CHECK(secondTextReady());
    CHECK(SDL_RemovePath(path));
    secondTextRefresh();
    CHECK(!secondTextReady() && !strcmp(settingsGet("text_second"), "pack:example"));
    CHECK(SDL_SaveFile(path, pack, sizeof pack - 1));
    secondTextRefresh();
    CHECK(secondTextReady() && !strcmp(secondTextSource(), "pack:example"));

    settingsSet("text_second", "image");
    CHECK(!secondTextReady());
    settingsSet("text_image1", path); /* only presence is checked here; F1 checks the image */
    CHECK(secondTextReady());
    menuImage = 1;
    CHECK(!secondTextImageFree() && !secondTextReady());
    menuImage = 0;
    CHECK(secondTextReady());
    CHECK(SDL_RemovePath(path));
    secondTextRefresh();
    CHECK(!secondTextReady() && !strcmp(settingsGet("text_second"), "image"));

    settingsSet("text_second", "other");
    enum { R2 = 2, L1 = 4, R1 = 8, SELECT = 0x100 };
    settingsSet("text_second_button", "select+r2");
    CHECK(!secondTextPad(SELECT | R2, SELECT | R2));
    CHECK(!secondTextPad(SELECT | R2, 0) && !secondTextPad(R2, 0));
    secondTextPad(0, 0);
    settingsSet("text_second_button", "L1");
    secondTextPad(R2, 0);
    CHECK(!requests);
    secondTextPad(L1, 0);
    secondTextPad(L1, 0);
    CHECK(requests == 1);
    settingsSet("text_second_button", "select + r1");
    secondTextPad(SELECT, 0);
    CHECK(requests == 1);
    secondTextPad(SELECT | R1, 0);
    secondTextPad(R1, 0);
    secondTextPad(SELECT | R1, 0);
    CHECK(requests == 3);
    /* Select in it is not the game's: neither in the chord nor as it is let go. Alone it still is, then. */
    secondTextPad(0, 0);
    online = 1;
    CHECK(!secondTextHoldsSelect() && !secondTextSwapButton());
    CHECK(live(SELECT) == SELECT && live(SELECT | L1) == (SELECT | L1) && !live(0));
    online = 0;
    CHECK(secondTextHoldsSelect() && selectChordFilter(0) == 0 && selectChordFilter(SELECT) == 0);
    CHECK(selectChordFilter(SELECT | R1) == 0 && selectChordFilter(0) == 0);
    CHECK(selectChordFilter(SELECT) == 0 && selectChordFilter(0) == SELECT);
    while (selectChordFilter(0)) {}
    settingsSet("text_second_button", "select");
    CHECK(secondTextPad(SELECT, 0) == SELECT && requests == 4 && selectChordFilter(SELECT) == 0);
    selectChordTaken(); /* pad.c, for a press that was taken */
    CHECK(selectChordFilter(0) == 0 && !secondTextPad(0, 0));
    requests = 3;
    settingsSet("text_second", "");
    CHECK(!secondTextHoldsSelect() && selectChordFilter(SELECT) == SELECT && selectChordFilter(0) == 0);
    settingsSet("text_second", "other");
    settingsSet("text_second_key", "Ctrl+Shift+G");
    CHECK(!secondTextKey(SDL_SCANCODE_G, SDL_KMOD_LCTRL));
    CHECK(!secondTextKey(SDL_SCANCODE_G, SDL_KMOD_LCTRL | SDL_KMOD_LSHIFT | SDL_KMOD_RALT));
    CHECK(secondTextKey(SDL_SCANCODE_G, SDL_KMOD_RCTRL | SDL_KMOD_LSHIFT) && requests == 4);
    settingsSet("text_second_button", "none");
    settingsSet("text_second_key", "none");
    secondTextPad(R2, 0);
    secondTextPad(0, 0);
    CHECK(!secondTextKey(SDL_SCANCODE_T, 0) && requests == 4);
    settingsSet("text_second_button", "select+wrong");
    settingsSet("text_second_key", "Shift+wrong");
    secondTextPad(SELECT | R2, 0);
    secondTextPad(0, 0);
    CHECK(requests == 4 && !secondTextKey(SDL_SCANCODE_T, SDL_KMOD_SHIFT));
    secondTextPad(R2, 0);
    CHECK(requests == 5 && secondTextKey(SDL_SCANCODE_T, 0) && requests == 6);
    settingsSet("text_second_key", "wrong+G");
    CHECK(!secondTextKey(SDL_SCANCODE_G, 0) && secondTextKey(SDL_SCANCODE_T, 0));

    SecondView view[SECOND_WINDOWS];
    reason = SECOND_SCRIPTS_DIFFER;
    CHECK(!secondTextOpen(view, 1) && notices == 1 && !strcmp(notice, "This room is not the same in the other release"));
    reason = SECOND_NO_LINE;
    CHECK(!secondTextOpen(view, 1) && notices == 1);
    fieldMapNumber++;
    CHECK(!secondTextOpen(view, 1) && notices == 2 && !strcmp(notice, "This line is not in the second language"));
    dialogue = "disc";
    CHECK(!swapping());
    printf("secondtext_controlstest: %d checks passed\n", checks);
    return 0;
}
