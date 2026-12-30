/* The battle event's window and the two on the world map. The reader's
 * test exercises the notes and the disc tables. Here we supply their
 * answers and check which line and rectangle reach the drawing. */
#include <string.h>

#include "common.h"
#include "battle/battle.h"
#include "field/field.h"
#include "pc_game.h"
#include "pc_wide.h"
#include "gpu/displayread.h"
#include "system/gametext.h"
#include "system/secondtext.h"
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

void displayPlace(int* x, int* y) { *x = *y = 0; }
static int screen, online, match = -1, sandbox, photo, asked;
int pcWideGetMode(void) { return screen; }
int netplayActive(void) { return online; }
int pcMinigameMatch(int* terms) { (void)terms; return match; }
int hwInWorld(void) { return sandbox; }
int photoActive(void) { return photo; }
s32 pcFieldDialogDx(s32 window) { (void)window; return 100; }
void uiRequestSecondText(void) { asked++; }
int gtCurrentDisc(void) { return 1; }
int gameTextOtherDiscs(void) { return 1; }
int gameTextSourceIs(int c, const char* source) { (void)c; (void)source; return 0; }
const char* gtPackDir(void) { return ""; }
void presentNotice(const char* fmt, ...) { (void)fmt; }

enum { STORY, NAME, INFO, PROMPT };
static u8 lines[4][4];
static int last, prompt, forgotten, letters, readTable, readLine;
static SecondValues readValues;
static const char* story;
const uint8_t* gameTextWindowStart(const void* window, int* age) {
    if (forgotten) return NULL;
    int id = window == battleEventVar1 ? STORY : window == &worldmapExitDialogWindow ? NAME : INFO;
    if (age) *age = last != id;
    return lines[prompt && id == last ? PROMPT : id];
}
/* A window's printer stands a letter into its line (window). */
const uint8_t* gameTextStartAround(const uint8_t* at, int resting) {
    (void)resting;
    for (int i = STORY; i <= INFO; i++) if (at == lines[i] + 1) return lines[i];
    return NULL;
}
int gameTextLineAt(const uint8_t* start, int* table) {
    *table = screen == PC_WIDE_BATTLE ? SECOND_BATTLE : SECOND_PLACE;
    for (int i = STORY; i <= INFO; i++) if (start == lines[i]) return i;
    return -1;
}
int gameTextWindowLine(const void* window, const uint8_t* start, int* table) {
    (void)window;
    return gameTextLineAt(start, table);
}
int gameTextWaits(const uint8_t* start, const uint8_t* at, int resting, int* before) {
    *before = at == start + 1 && !resting;
    return 1;
}
int gameTextLinesUnder(const uint8_t* start, int rows, int last) {
    (void)start; (void)rows; (void)last;
    return 0;
}
int gameTextSecondLine(const char* source, int disc, int room, int line, const SecondValues* v, SecondLine* out) {
    (void)source; (void)disc; (void)room; (void)line; (void)v; (void)out;
    return 0;
}
int gameTextSecondTable(const char* source, int table, int line, const SecondValues* v, SecondLine* out) {
    static SecondItem items[32];
    if (strcmp(source, "other")) return 0;
    readTable = table;
    readLine = line;
    readValues = *v;
    for (int i = 0; i < letters; i++) items[i] = (SecondItem){.rows = {0x80}, .width = 3};
    if (story) {
        for (int i = 0; story[i]; i++) {
            unsigned char c = (unsigned char)story[i];
            items[i] = c == '\n' ? (SecondItem){.kind = SECOND_NEWLINE}
                                 : (SecondItem){.rows = {c == ' ' ? 0 : 0x7E}, .width = 2, .character = c};
        }
    }
    *out = (SecondLine){.items = items, .count = story ? (int)strlen(story) : letters};
    return 1;
}

static DialogWindow18 window(int id, int x, int y, int units, int rows) {
    return (DialogWindow18){.m4_x = x, .m6_y = y, .mA_width1 = units | 1, .mC_height = rows,
                            .m14_lineHeight = 14, .m10_flags = 4, .m1C_currentStringToPrint = lines[id] + 1,
                            .m70_vars = {41, 42}, .m80_stringRef = 17};
}

static int battle(void) {
    static sBattleVar1 battle;
    static DialogWindow18 text;
    SecondView view[SECOND_WINDOWS];
    SecondWindow *w = &view->window, found[SECOND_WINDOWS];
    screen = PC_WIDE_BATTLE;
    CHECK(!secondTextFind(found));
    battleVar1 = &battle;
    battle.mC9_dialog = 1;
    CHECK(!secondTextFind(found));
    battleEventVar1 = &text;
    CHECK(!secondTextFind(found));
    letters = 8;
    /* As battleEvent_DisplayDialog: a 42-unit script, a portrait and
     * 24 pixels of padding. The printer makes the width odd. */
    for (int right = 0; right <= 1; right++) {
        int left = 32, x = left + 12 + (right ? 0 : 64);
        text = window(STORY, x, 24, 42, 4);
        DialogWindow18 before;
        memcpy(&before, &text, sizeof text);
        CHECK(secondTextReady() && secondTextOpen(view, 1));
        CHECK(readTable == SECOND_BATTLE && readLine == STORY && w->table == readTable && w->line == readLine);
        CHECK(readValues.m70_vars[1] == 42 && readValues.m80_stringRef == 17);
        CHECK(w->x == x && w->y == 24 && w->rows == 4 && w->units == 43 && w->lineHeight == 14);
        CHECK(!w->boxless && !w->choice && w->waits == 1 && w->waitsBefore == 1);
        CHECK(w->left >= left + (right ? 4 : 68) && w->right <= left + 42 * 4 + 24 + (right ? -4 : 60));
        CHECK(w->top >= 16 + 3 && w->bottom <= 16 + 4 * 13 + 20 - 3);
        CHECK(!memcmp(&text, &before, sizeof text));
        forgotten = 1; /* a loaded state's */
        CHECK(secondTextFind(found) && found->line == STORY && found->waitsBefore == 1);
        text.m20_savedString = lines[STORY] + 1; /* inside a name */
        text.m1C_currentStringToPrint = lines[INFO] + 2;
        text.m10_flags |= 0x80;
        CHECK(secondTextFind(found) && found->line == STORY);
        text.m10_flags &= ~0x80;
        CHECK(!secondTextFind(found));
        forgotten = 0;
    }
    /* A portrait in the opening fight leaves seven wide letters. With
     * the opening quote and comma, the first word needs 16 narrow ones. */
    text = window(STORY, 140, 24, 21, 4);
    story = "Fei\n\"Reinforcements, huh?!\"";
    CHECK(secondTextOpen(view, 1) && view->pages.pages->small && view->pages.count == 1 && !view->pages.cut);
    const SecondPlace* at = view->pages.places;
    CHECK(at[3].item == 4 && at[3].row == 1 && at[18].row == 1 && at[18].item == 19);
    BacklogEntry pixels;
    CHECK(gtPagesDraw(&view->pages, 0, &pixels) && pixels.width * 2 <= (w->right - w->x) * 3);
    story = NULL;
    text = window(STORY, 44, 24, 42, 4);
    /* The "go on" sign: where the game drew it last, and a step before; an older one elsewhere is not it. */
    static sBattleVar0 drawn;
    POLY_FT4* sign = drawn.m27C8_selectionCursor[0];
    battleVar0 = &drawn;
    for (int half = 0; half < 2; half++) {
        const int x = 200 + half, y = 60 + half;
        sign[half].x0 = sign[half].x1 = x, sign[half].x2 = sign[half].x3 = x + 8;
        sign[half].y0 = sign[half].y2 = y, sign[half].y1 = sign[half].y3 = y + 8;
    }
    battle.m100_countOf27C8 = 1;
    battle.mCF_isWaitingForInput = 1;
    CHECK(secondTextFind(found) && found->mark[0].right == 0);
    battle.m9E_render27C8 = 1;
    CHECK(secondTextFind(found) && found->mark[0].left == 200 && found->mark[0].top == 60 && found->mark[0].right == 209 &&
          found->mark[0].bottom == 69 && found->mark[1].right == 0);
    for (int half = 0; half < 2; half++) { /* the cursor of a target, before the first picture has the sign */
        sign[1].x0 = sign[1].x1 = half ? 280 : 100, sign[1].x2 = sign[1].x3 = half ? 288 : 160;
        CHECK(secondTextFind(found) && found->mark[0].left == 200 && found->mark[0].right == 208 && found->mark[0].bottom == 68);
        CHECK(found->mark[1].right == 0);
    }
    battle.mCF_isWaitingForInput = 0; /* a target's cursor */
    CHECK(secondTextFind(found) && found->mark[0].right == 0);
    battle.mC9_dialog = 0;
    CHECK(!secondTextReady() && !secondTextOpen(view, 1));
    secondTextPad(2, 0);
    battle.mC9_dialog = 1;
    secondTextPad(2, 0);
    CHECK(!asked); /* already held */
    secondTextPad(0, 0);
    return 0;
}

static int places(void) {
    SecondView view[SECOND_WINDOWS];
    SecondWindow *w = &view->window, found[SECOND_WINDOWS];
    DialogWindow18Line row = {.m58_widthDiv4 = 24};
    screen = PC_WIDE_WORLDMAP;
    CHECK(!secondTextReady() && !secondTextOpen(view, 1));
    last = NAME;
    worldmapExitDialogWindow = window(NAME, 160, 120, 32, 1);
    worldmapExitDialogWindow.m28_perLineBuffer = &row;
    letters = 5;
    CHECK(secondTextOpen(view, 1) && w->boxless && w->rows == 1);
    CHECK(readTable == SECOND_PLACE && readLine == NAME && w->x == 160 && w->y == 120);
    CHECK(w->units == 24 && w->left == 156 && w->right == 260 && w->top == 116 && w->bottom == 138);
    forgotten = 1; /* loaded state: still visible, no printer notes, the start found from the printer's place */
    CHECK(secondTextReady() && secondTextOpen(view, 1) && readLine == NAME && w->x == 160 && w->units == 24);
    worldmapExitDialogWindow.m1C_currentStringToPrint = lines[PROMPT] + 1;
    CHECK(!secondTextReady() && !secondTextOpen(view, 1));
    worldmapExitDialogWindow.m1C_currentStringToPrint = lines[NAME] + 1;
    worldmapInfoDialogWindow = window(INFO, 160, 120, 32, 4); /* both: the one on top is not known */
    CHECK(!secondTextReady() && !secondTextOpen(view, 1));
    worldmapExitDialogWindow.m10_flags = 2;
    CHECK(secondTextFind(found) && found->line == INFO);
    worldmapExitDialogWindow.m10_flags = 4;
    worldmapInfoDialogWindow.m10_flags = 0;
    forgotten = 0;
    letters = 11;
    CHECK(secondTextOpen(view, 1) && w->x == 160 && w->units == 33 && w->right == 296 && view->pages.count == 1);
    letters = 21;
    CHECK(secondTextOpen(view, 1) && w->units == 60 && view->pages.count == 2);
    CHECK(w->x == 76 && w->left == 72 && w->right == 320 && row.m58_widthDiv4 == 24);
    last = INFO;
    worldmapInfoDialogWindow = window(INFO, 160, 120, 32, 4);
    CHECK(secondTextOpen(view, 1) && !w->boxless && readLine == INFO && w->rows == 4 && w->units == 33);
    CHECK(w->x == 160 && w->y == 120 && w->left == 155 && w->right == 293 && w->top == 115 && w->bottom == 177);
    prompt = 1;
    CHECK(!secondTextReady() && !secondTextOpen(view, 1));
    prompt = 0;
    last = NAME;
    CHECK(secondTextFind(found) && found->line == NAME);
    worldmapExitDialogWindow.m10_flags = 2;
    CHECK(secondTextFind(found) && found->line == INFO);
    unsigned others[] = {1, 0x80, 0x100}; /* L2, Square, Select */
    for (int i = 0; i < 3; i++) {
        secondTextPad(others[i] | 2, 0);
        secondTextPad(0, 0);
        CHECK(!asked);
    }
    online = 1;
    CHECK(!secondTextReady());
    online = 0;
    match = 1;
    CHECK(!secondTextReady());
    match = -1;
    sandbox = 1;
    CHECK(!secondTextReady());
    sandbox = 0;
    photo = 1;
    CHECK(!secondTextReady());
    photo = 0;
    /* Reverse with a place name up. Triangle or Square is the throttle. */
    CHECK(!secondTextPad(0x10, 0) && !secondTextPad(0x12, 0) && !secondTextPad(0, 0));
    CHECK(!secondTextPad(0x80, 0) && !secondTextPad(0x82, 0) && !secondTextPad(0, 0));
    CHECK(!asked);
    secondTextPad(2, 0);
    secondTextPad(0, 0);
    CHECK(asked == 1);
    screen = PC_WIDE_MENU;
    CHECK(!secondTextReady());
    screen = PC_WIDE_WORLDMAP;
    worldmapInfoDialogWindow.m10_flags = 0;
    secondTextPad(2, 0);
    CHECK(asked == 1 && !secondTextReady());
    return 0;
}

int main(void) {
    CHECK(!testSetEnv("XG_SETTINGS", "none"));
    CHECK(!testSetEnv("XG_TEXT_SECOND", "other"));
    CHECK(!testSetEnv("XG_TEXT_SECOND_BUTTON", "r2"));
    CHECK(!battle());
    CHECK(!places());
    printf("secondtext_placestest: %d checks passed\n", checks);
    return 0;
}
