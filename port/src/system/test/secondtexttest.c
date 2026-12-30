/* Which window's line is swapped, when a press counts, and where the panel
 * goes (system/secondtext.c, ui/secondtext_layout.h), with made-up windows. */
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "battle/battle.h"
#include "field/field.h"
#include "pc_game.h"
#include "pc_wide.h"
#include "ui/secondtext_layout.h"

#include "gpu/displayread.h"
#include "system/gametext.h"

static int checks, failures;
#include "test/check.h"
#include "test/env.h"

/* ---- the game and the port around it ---- */

DialogWindow gDialogWindows[4];
s32 fieldMapNumber;
u16 fontPalettes[32] = {0, 0x7FFF, 0x1084};

/* The battle's and the world map's windows: secondtext_placestest.c. */
sBattleVar0* battleVar0;
sBattleVar1* battleVar1;
DialogWindow18* battleEventVar1;
DialogWindow18 worldmapExitDialogWindow, worldmapInfoDialogWindow;
const uint8_t* gameTextStartAround(const uint8_t* at, int resting) { (void)at; (void)resting; return NULL; }
const uint8_t* gameTextWindowStart(const void* window, int* age) { (void)window; (void)age; return NULL; }

static int displayY;
void displayPlace(int* x, int* y) { *x = 0, *y = displayY; }
static int screen = PC_WIDE_FIELD, online, match = -1, sandbox, photo, shift, asked;
int pcWideGetMode(void) { return screen; }
int netplayActive(void) { return online; }
int pcMinigameMatch(int* terms) { (void)terms; return match; }
int hwInWorld(void) { return sandbox; }
int photoActive(void) { return photo; }
s32 pcFieldDialogDx(s32 window) { return window == 1 ? shift : 0; }
void uiRequestSecondText(void) { asked++; }
int uiTextSwapBlocked(void) { return 0; }
void uiTextLanguageName(char* out, int size) { (void)size; *out = 0; }
int gameTextSwapLanguage(const char* source) { (void)source; return 1; }
int gtCurrentDisc(void) { return 1; }
int gameTextOtherDiscs(void) { return 3; }
const char* gtPackDir(void) { return NULL; }
void presentNotice(const char* fmt, ...) { (void)fmt; }
void presentNoticeValue(const char* fmt, const char* value, const char* why) { (void)fmt; (void)value; (void)why; }

/* The room's table: line 3 and 5 share a place, line 7's text. */
static const u8 lines[16][8] = {{0}};
static int windowLines[4] = {-1, -1, -1, -1};
int gameTextLineAt(const uint8_t* start, int* table) {
    int at = (int)(start - lines[0]);
    *table = SECOND_ROOM;
    if (at < 0 || at >= (int)sizeof lines || at % 8 != 0 || at / 8 == 3) return -1;
    return at / 8;
}
int gameTextWindowLine(const void* window, const uint8_t* start, int* table) {
    for (int i = 0; i < 4; i++) {
        if (window == &gDialogWindows[i].m18_text && start == gDialogWindows[i].mA8_dialogPointer &&
            windowLines[i] >= 0) {
            *table = SECOND_ROOM;
            return windowLines[i];
        }
    }
    return gameTextLineAt(start, table);
}

static const uint8_t *askedStart, *askedAt;
static int askedResting;
int gameTextWaits(const uint8_t* start, const uint8_t* at, int resting, int* before) {
    askedStart = start, askedAt = at, askedResting = resting;
    *before = at > start ? 1 : 0;
    return 1;
}

static int under, askedRows, askedLast;
int gameTextLinesUnder(const uint8_t* start, int rows, int last) {
    (void)start;
    askedRows = rows, askedLast = last;
    return under;
}

static int shown; /* the game shows the second language itself */
int gameTextSourceIs(int category, const char* source) {
    return category == GT_DIALOGUE && !strcmp(source, "other") && shown;
}

s16 dialogWindowVramRects[19 * 4] = {[32] = 0x20, 0x1C0, 8, 16};

static SecondReason reason;
static int missingLine = -1;
static SecondItem items[64];
static int itemCount = 8;
static struct {
    int disc, room, line, calls;
    SecondValues values;
} read_;
int gameTextSecondTable(const char* source, int table, int line, const SecondValues* values, SecondLine* out) {
    (void)source; (void)table; (void)line; (void)values; (void)out;
    return 0;
}
int gameTextSecondLine(const char* source, int disc, int room, int line, const SecondValues* values, SecondLine* out) {
    (void)source;
    read_.disc = disc, read_.room = room, read_.line = line, read_.values = *values;
    read_.calls++;
    *out = (SecondLine){.reason = reason};
    if (line == missingLine) out->reason = SECOND_NO_LINE;
    if (out->reason != SECOND_OK) return 0;
    out->items = items;
    out->count = itemCount;
    return 1;
}

/* ---- windows ---- */

enum { FACE_NONE, FACE_LEFT, FACE_RIGHT };

/* As createDialogWindow makes it: `units` is the frame's, 17 of them the portrait's. */
static DialogWindow* window(int i, int line, int priority, int x, int y, int units, int rows, int face) {
    DialogWindow* d = &gDialogWindows[i];
    memset(d, 0, sizeof *d);
    d->mAC_frame.m0_x = (s16)x;
    d->mAC_frame.m2_y = (s16)y;
    d->mAC_frame.m4_width = (s16)(units * 4 + 0x10);
    d->mAC_frame.m6_height = (s16)(rows * 14 + 0x10);
    d->m18_text.m4_x = (s16)(x + 8 + (face == FACE_LEFT ? 0x44 : 0));
    d->m18_text.m6_y = (s16)(y + 8);
    d->m18_text.mA_width1 = (s16)(units | 1);
    d->m18_text.mC_height = (s16)rows;
    d->m18_text.m14_lineHeight = 14;
    d->m18_text.m10_flags = 6;
    d->mA8_dialogPointer = (u8*)lines[line];
    d->m18_text.m1C_currentStringToPrint = (u8*)lines[line];
    d->m494_hasPortrait = face != FACE_NONE;
    d->m40C_flags = face == FACE_RIGHT ? 0x20 : 0;
    d->m37C_cursor.m0_state = -1;
    d->m410_priority = (u16)priority;
    return d;
}

static void noWindows(void) {
    memset(gDialogWindows, 0, sizeof gDialogWindows);
    for (int i = 0; i < 4; i++) {
        gDialogWindows[i].m40E_state = -1;
        gDialogWindows[i].m410_priority = 0xFFFF;
        gDialogWindows[i].m37C_cursor.m0_state = -1;
    }
}

static void finding(void) {
    SecondWindow w[SECOND_WINDOWS];
    noWindows();
    EXPECT(!secondTextFind(w));
    window(0, 1, 2, 12, 16, 40, 4, FACE_NONE);
    window(1, 2, 1, 12, 100, 40, 4, FACE_NONE);
    EXPECT(secondTextFind(w) == 2 && w[0].line == 2 && w[1].line == 1); /* the later one first */
    window(2, 4, 0, 60, 40, 20, 3, FACE_NONE); /* over the first */
    EXPECT(secondTextFind(w) == 2 && w->line == 4 && w->table == SECOND_ROOM && w->x == 68 && w->y == 48 &&
           w->units == 21 && w->rows == 3 && w->lineHeight == 14 && !w->choice && w[1].line == 2);
    gDialogWindows[1].m412_onTop = 1; /* the game keeps this one in front */
    EXPECT(secondTextFind(w) == 2 && w[0].line == 2 && w[1].line == 4);
    gDialogWindows[1].mAC_frame.m2_y = 97; /* and now it reaches the third window's last line */
    EXPECT(secondTextFind(w) == 1 && w->line == 2);
    gDialogWindows[1].mAC_frame.m2_y = 98;
    EXPECT(secondTextFind(w) == 2);
    gDialogWindows[1].mAC_frame.m2_y = 60;
    gDialogWindows[1].mAC_frame.m0_x = 156; /* beside it */
    EXPECT(secondTextFind(w) == 2);
    shift = -1; /* a wide picture's shift counts */
    EXPECT(secondTextFind(w) == 1);
    shift = 0;
    gDialogWindows[1].m40E_state = -1; /* closed: the flag alone does not count */
    EXPECT(secondTextFind(w) == 1 && w->line == 4);
    gDialogWindows[2].m408_openAnimationCounter = 3; /* still opening */
    EXPECT(!secondTextFind(w));
    gDialogWindows[2].m408_openAnimationCounter = 0;
    gDialogWindows[2].m18_text.m10_flags = 2; /* no text yet */
    EXPECT(!secondTextFind(w));
    window(2, 3, 0, 60, 40, 20, 3, FACE_NONE); /* a place two lines share */
    EXPECT(!secondTextFind(w));
    windowLines[2] = 56; /* known from createDialogWindow (as US 619.56) */
    EXPECT(secondTextFind(w) == 1 && w->table == SECOND_ROOM && w->line == 56);
    windowLines[2] = -1;
    window(2, 7, 0, 60, 40, 20, 3, FACE_NONE)->mA8_dialogPointer = NULL;
    EXPECT(!secondTextFind(w));
    window(2, 7, 0, 60, 40, 2, 3, FACE_LEFT); /* no room for a letter */
    EXPECT(!secondTextFind(w));
    window(2, 7, 0, 60, 40, 20, 3, FACE_NONE);
    screen = PC_WIDE_BATTLE;
    EXPECT(!secondTextFind(w));
    screen = PC_WIDE_FIELD;
    EXPECT(secondTextFind(w));

    DialogWindow* d = window(2, 7, 0, 60, 40, 20, 3, FACE_NONE);
    d->m37C_cursor.m0_state = 0;
    d->m37C_cursor.m4_numMaxMultiChoiceSelection = 3;
    d->m37C_cursor.m6_currentMultiChoiceSelection = 1;
    d->m37C_cursor.m20_sprt[0] = (SPRT){.x0 = 82, .y0 = 62, .w = 8, .h = 12};
    d->m18_text.m70_vars[2] = 77;
    d->m18_text.m80_stringRef = 0x105;
    EXPECT(secondTextFind(w) && w->choice == 3 && w->chosen == 1 && w->hand.x == 82 && w->hand.w == 8 && w->hand.h == 12);
    EXPECT(w->hand.page[0] == 0xA00 + 32 && w->hand.page[1] == 0x1C0 && w->mark[0].right == 90 && w->mark[0].top == 62);
    EXPECT(w->mark[1].right == 0);
    d->m37C_cursor.m20_sprt[1] = (SPRT){.x0 = 82, .y0 = 76, .w = 8, .h = 12}; /* the other half, a line lower */
    d->m3C4_waitIcon.m0_state = 0;
    d->m3C4_waitIcon.m1C_sprt[0] = (SPRT){.x0 = 120, .y0 = 80, .w = 12, .h = 9};
    d->m3C4_waitIcon.m1C_sprt[1] = (SPRT){.x0 = 121, .y0 = 80, .w = 12, .h = 9};
    EXPECT(secondTextFind(w) && w->mark[0].left == 120 && w->mark[0].right == 133 && w->mark[1].top == 62 &&
           w->mark[2].top == 76 && w->mark[3].right == 0);
    d->m3C4_waitIcon.m0_state = -1;
    gDialogWindows[2].m410_priority = 1; /* the game draws no hand in a window behind */
    EXPECT(secondTextFind(w) && !w->choice);
    gDialogWindows[2].m410_priority = 0;
    d->m494_hasPortrait = 1;
    EXPECT(secondTextFind(w) && w->hand.x == 60 + 0x5A);
    d->m494_hasPortrait = 0;
    EXPECT(secondTextFind(w) && w->values.m70_vars[2] == 77 && w->values.m80_stringRef == 0x105);
    /* how far the printer is */
    EXPECT(askedStart == lines[7] && askedAt == lines[7] && !askedResting && w->waitsBefore == 0 && w->waits == 1);
    d->m18_text.m1C_currentStringToPrint = (u8*)lines[7] + 5;
    d->m18_text.m10_flags = 6 | 0x48; /* it waits for a button */
    EXPECT(secondTextFind(w) && askedAt == lines[7] + 5 && askedResting && w->waitsBefore == 1);
    d->m18_text.m1C_currentStringToPrint = (u8*)"Fei"; /* inside a name */
    d->m18_text.m20_savedString = (u8*)lines[7] + 2;
    d->m18_text.m10_flags = 6 | 0x80;
    EXPECT(secondTextFind(w) && askedAt == lines[7] + 2 && !askedResting);
    d->m18_text.m10_flags = 6;
    d->m18_text.m6C_autoClose = 1; /* it closes by itself */
    EXPECT(secondTextFind(w) && askedResting);
}

static void presses(void) {
    enum { L2 = 1, R2 = 2, SQUARE = 0x80, SELECT = 0x100, RIGHT = 0x2000, T = 23 /* SDL_SCANCODE_T */ };
    noWindows();
    secondTextPad(R2, 0); /* before there is a line... */
    window(0, 1, 0, 12, 16, 40, 4, FACE_NONE);
    EXPECT(secondTextPad(R2, 0) == 0); /* ...and still held */
    EXPECT(asked == 0);
    secondTextPad(0, 0);
    EXPECT(secondTextPad(R2, 0) == R2); /* taken from the game */
    EXPECT(asked == 1);
    EXPECT(secondTextPad(R2 | RIGHT, 0) == R2); /* for as long as it is held */
    EXPECT(asked == 1);
    secondTextPad(RIGHT, 0);
    secondTextPad(R2 | RIGHT, 0);
    EXPECT(asked == 2);
    static const int others[] = {L2, SQUARE, SELECT};
    for (int i = 0; i < 3; i++) {
        secondTextPad((unsigned)others[i], 0);
        EXPECT(secondTextPad((unsigned)others[i] | R2, 0) == 0);
        secondTextPad(R2, 0); /* the other one let go first: no new press */
        secondTextPad(0, 0);
        EXPECT(asked == 2);
    }
    EXPECT(secondTextKey(T, 0) && asked == 3);
    EXPECT(!secondTextKey(T + 1, 0) && asked == 3);
    int* const no[] = {&online, &sandbox, &photo};
    for (int i = 0; i < 3; i++) {
        *no[i] = 1;
        EXPECT(!secondTextSwapButton() && !secondTextSwapPad(CONTROL_SWAP));
        secondTextSwapPad(0);
        secondTextPad(R2, 0);
        secondTextPad(0, 0);
        EXPECT(!secondTextReady() && !secondTextKey(T, 0) && asked == 3);
        *no[i] = 0;
    }
    match = 2; /* a minigame match */
    EXPECT(!secondTextSwapButton() && !secondTextSwapPad(CONTROL_SWAP));
    secondTextSwapPad(0);
    secondTextPad(R2, 0);
    secondTextPad(0, 0);
    EXPECT(!secondTextReady() && asked == 3);
    match = -1;
    EXPECT(secondTextReady());
    noWindows();
    EXPECT(!secondTextReady() && !secondTextKey(T, 0) && asked == 3); /* the key is the game's then */
}

/* A press waits until the screen has the windows as the game has them: three pictures more. */
static void settles(void) {
    noWindows();
    secondTextWatch();
    DialogWindow* d = window(0, 1, 0, 12, 16, 40, 4, FACE_NONE);
    int vblanks = 0;
    for (displayY = 0; vblanks < 9; vblanks++, displayY = vblanks / 2 % 2 * 256) { /* a picture every second vblank */
        secondTextWatch();
        if (secondTextSettled()) break;
    }
    EXPECTF(vblanks == 6, "%d", vblanks);
    secondTextWatch();
    EXPECT(secondTextSettled());
    d->m18_text.m1C_currentStringToPrint += 1; /* the next page: the waits before it are others */
    secondTextWatch();
    EXPECT(!secondTextSettled());
    for (vblanks = 1; vblanks < 40 && !secondTextSettled(); vblanks++) secondTextWatch(); /* no new picture comes */
    EXPECTF(vblanks == 17, "%d", vblanks);
    d->m37C_cursor.m4_numMaxMultiChoiceSelection = 2; /* the hand comes, at the first answer */
    d->m37C_cursor.m0_state = 0;
    secondTextWatch();
    EXPECT(!secondTextSettled());
    d->m37C_cursor.m0_state = -1;
    while (!secondTextSettled()) secondTextWatch();
    for (vblanks = 0; vblanks < 40; vblanks++) { /* never still: the press gets its answer all the same */
        d->mAC_frame.m2_y++;
        secondTextWatch();
        if (secondTextSettled()) break;
    }
    EXPECTF(vblanks == 30, "%d", vblanks);
    d->mAC_frame.m2_y -= 31;
}

static void opening(void) {
    SecondView v[SECOND_WINDOWS];
    noWindows();
    EXPECT(!secondTextOpen(v, 1) && read_.calls == 0);
    DialogWindow* d = window(0, 9, 0, 12, 16, 8, 2, FACE_NONE);
    d->m18_text.m70_vars[1] = 5;
    fieldMapNumber = 0x4000 | 123;
    for (int i = 0; i < 8; i++) {
        items[i] = (SecondItem){.rows = {3}, .width = 2, .kind = i == 3 ? SECOND_WAIT : SECOND_LETTER, .character = 'a'};
    }
    EXPECT(secondTextOpen(v, 1) && v->pages.count == 2 && v->first == 0 && v->body == 0x7FFF && v->outline == 0x1084);
    EXPECT(read_.disc == 1 && read_.room == 123 && read_.line == 9 && read_.values.m70_vars[1] == 5);
    d->m18_text.m1C_currentStringToPrint += 4; /* behind the wait */
    EXPECT(secondTextOpen(v, 1) && v->first == 1);
    reason = SECOND_NO_LINE;
    EXPECT(!secondTextOpen(v, 1));
    reason = SECOND_OK;
    memset(items, 0, sizeof items); /* nothing but blanks */
    EXPECT(!secondTextOpen(v, 1));
    int calls = read_.calls;
    /* Two windows, each with its own copy of its line; one whose line is missing is left out. */
    for (int i = 0; i < 8; i++) items[i] = (SecondItem){.rows = {3}, .width = 2, .character = 'a'};
    window(0, 9, 1, 12, 16, 20, 2, FACE_NONE);
    window(2, 4, 0, 12, 100, 20, 2, FACE_NONE);
    EXPECT(secondTextOpen(v, 1) == 2 && v[0].window.line == 4 && v[1].window.line == 9 && !v->pages.pages->small && v->chosenPage == -1);
    EXPECT(v[0].pages.places != v[1].pages.places && v[1].pages.pages->count == 8);
    missingLine = 4;
    EXPECT(secondTextOpen(v, 1) == 1 && v->window.line == 9 && v->pages.line->count == 8);
    missingLine = -1;
    noWindows();
    /* 16 units in a window of 11: they stand whole in smaller letters. In one of 9 even the smaller letters need a hyphen and a turn. */
    window(0, 9, 0, 12, 16, 10, 1, FACE_NONE);
    EXPECT(secondTextOpen(v, 1) == 1 && v->pages.pages->small && v->pages.count == 1 && v->pages.pages->count == 8);
    EXPECT(secondTextOpen(v, 0) == 1 && !v->pages.pages->small && v->pages.count == 2); /* a shader's picture has no room for them */
    window(0, 9, 0, 12, 16, 8, 1, FACE_NONE);
    EXPECT(secondTextOpen(v, 1) == 1 && v->pages.pages->small && v->pages.count == 2 && v->pages.pages->count == 6 &&
           v->pages.places[5].hyphen);
    /* A word longer than the row is cut there, and whole in smaller letters. */
    window(0, 9, 0, 12, 16, 10, 2, FACE_NONE);
    EXPECT(secondTextOpen(v, 1) == 1 && v->pages.pages->small && v->pages.count == 1 && v->pages.pages->rows == 1);
    EXPECT(secondTextOpen(v, 0) == 1 && !v->pages.pages->small && v->pages.count == 1 && v->pages.pages->rows == 2);
    /* A question and two answers, the second one chosen: its row, in the game's colour for it. */
    items[3].kind = items[5].kind = SECOND_NEWLINE;
    d = window(0, 9, 0, 12, 16, 20, 4, FACE_NONE);
    d->m37C_cursor.m0_state = 0;
    d->m37C_cursor.m4_numMaxMultiChoiceSelection = 2;
    d->m37C_cursor.m6_currentMultiChoiceSelection = 1;
    EXPECT(secondTextOpen(v, 1) == 1 && v->chosenPage == 0 && v->chosenRow == 2 && v->chosenEnd == 2);
    EXPECT(v->chosenBody == 0x7CFF && v->chosenOutline == 0x1C07);
    d->m37C_cursor.m6_currentMultiChoiceSelection = 0;
    EXPECT(secondTextOpen(v, 1) == 1 && v->chosenRow == 1);
    /* A line stands under the answers: the hand is at the second line, not at the last. */
    d->m37C_cursor.m2_startOfMultiChoice = 1;
    d->m37C_cursor.m4_numMaxMultiChoiceSelection = 1;
    under = 1;
    EXPECT(secondTextOpen(v, 1) == 1 && v->chosenRow == 1 && askedRows == 4 && askedLast == 1);
    under = 0;
    d->m37C_cursor.m2_startOfMultiChoice = 0;
    /* On a page of its own: that one is first. */
    d = window(0, 9, 0, 12, 16, 3, 1, FACE_NONE);
    d->m37C_cursor.m0_state = 0;
    d->m37C_cursor.m4_numMaxMultiChoiceSelection = 2;
    d->m37C_cursor.m6_currentMultiChoiceSelection = 1;
    EXPECT(secondTextOpen(v, 0) == 1 && v->pages.count == 4 && v->first == 3 && v->chosenPage == 3 && v->chosenRow == 0);
    /* Unindented answers after a wrapped question (US room 14 line 4: 35x3): each answer keeps its own row. */
    const char* rest = "Would you like to rest?\nYes\nNo";
    itemCount = (int)strlen(rest);
    for (int i = 0; i < itemCount; i++) {
        char ch = rest[i];
        items[i] = ch == '\n' ? (SecondItem){.kind = SECOND_NEWLINE}
                              : (SecondItem){.rows = {ch == ' ' ? 0 : 3}, .width = 2, .character = (uint8_t)ch};
    }
    d = window(0, 9, 0, 12, 16, 34, 3, FACE_NONE); /* 35x3 text area */
    d->m37C_cursor.m0_state = 0;
    d->m37C_cursor.m4_numMaxMultiChoiceSelection = 2;
    d->m37C_cursor.m6_currentMultiChoiceSelection = 0;
    EXPECT(secondTextOpen(v, 0) == 1 && v->chosenPage == 0 && v->chosenRow == 2 && v->chosenEnd == 2);
    EXPECT(secondTextOpen(v, 1) == 1 && v->pages.pages->small && v->pages.count == 1 && v->chosenPage == 0 && v->chosenRow == 1);
    d->m37C_cursor.m6_currentMultiChoiceSelection = 1;
    EXPECT(secondTextOpen(v, 0) == 1 && v->chosenPage == 1 && v->chosenRow == 0 && v->chosenEnd == 0);
    EXPECT(secondTextOpen(v, 1) == 1 && v->pages.pages->small && v->pages.count == 1 && v->chosenPage == 0 && v->chosenRow == 2);
    itemCount = 8;

    calls = read_.calls;
    shown = 1;
    EXPECT(!secondTextOpen(v, 1) && read_.calls == calls);
    shown = 0;
}

static int inside(const SecondRect* r, int left, int top, int right, int bottom) {
    return r->left >= left && r->top >= top && r->right <= right && r->bottom <= bottom && r->left < r->right &&
           r->top < r->bottom;
}

static void panels(void) {
    static const int shifts[] = {0, -53, 53}; /* 4:3 and a 16:9 picture's margins */
    for (int s = 0; s < 3; s++) {
        shift = shifts[s];
        for (int face = FACE_NONE; face <= FACE_RIGHT; face++) {
            for (int units = 24; units <= 72; units += 7) {
                SecondWindow w[SECOND_WINDOWS];
                noWindows();
                int x = 12, y = 140, rows = 4, wide = units * 4 + 16, high = rows * 14 + 16;
                window(1, 1, 0, x, y, units, rows, face);
                EXPECT(secondTextFind(w));
                SecondRect p = secondTextPanel(w);
                int left = x + shift, right = left + wide;
                EXPECTF(inside(&p, left, y, right, y + high), "face %d, %d units, shift %d", face, units, shift);
                if (face == FACE_LEFT) EXPECT(p.left >= left + 4 + 64);
                if (face == FACE_RIGHT) EXPECT(p.right <= right - 4 - 64);
                /* the room for the text, one unit more than the script's as the printer has it, and all of it covered */
                int own = units - (face != FACE_NONE ? 17 : 0);
                EXPECTF(w->units == own + 1, "%d of %d", w->units, own);
                EXPECT(w->x == left + 8 + (face == FACE_LEFT ? 0x44 : 0) && p.left <= w->x - 3 && p.top <= w->y - 3);
                EXPECT(p.right >= w->x + w->units * 4 && p.bottom >= secondTextRow(w, rows - 1) + 13);
                EXPECT(secondTextLeft(w, 0, w->units * 4 + 2) == w->x);
                EXPECT(secondTextLeft(w, 1, w->units * 6) == w->x);
                if (w->units & 1) {
                    int pixels = w->units * 6 + 4; /* last narrow glyph plus its outline */
                    int start = secondTextLeft(w, 1, pixels);
                    EXPECT(start >= p.left && start * 3 + pixels * 2 <= p.right * 3);
                }
                SecondRect c = secondTextCount(w, 14);
                EXPECT(c.left >= p.left && c.right < p.right && c.top >= secondTextRow(w, rows - 1) + 13);
                EXPECT(c.top <= w->bottom && c.bottom >= w->bottom); /* on the frame's edge */
                for (w->rows = 1; w->rows <= 5; w->rows++) { /* smaller letters: as much room above as below */
                    int more = w->rows * 3 / 2;
                    float above = secondTextRowTop(w, 1, 0) - (float)w->y, end = secondTextRowTop(w, 1, more) - (float)w->y;
                    EXPECTF(above >= 0 && above + end > (float)(w->rows * 14) - 0.01f && above + end < (float)(w->rows * 14) + 0.01f,
                            "%d rows: %f, %f", w->rows, (double)above, (double)end);
                }
                EXPECT(secondTextRowTop(w, 0, 2) == (float)(w->y + 28) && secondTextSize(0) == 1.0f);
            }
        }
    }
    shift = 0;
}

int main(void) {
    EXPECT(!testSetEnv("XG_SETTINGS", "none") && !testSetEnv("XG_TEXT_SECOND", "other"));
    finding();
    presses();
    settles();
    opening();
    panels();
    printf("secondtexttest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
