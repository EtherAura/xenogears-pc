/* Two languages at once: which line is on the screen, and what it says in the
 * second language (secondtext.h; xg-htn.63.8.3). The game's windows are only
 * read. Host state: nothing here goes into a save state. */
#include "secondtext.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "battle/battle.h"
#include "field/field.h"
#include "pc_game.h"
#include "pc_minigame.h"
#include "pc_wide.h"

#include "gpu/displayread.h"
#include "settings.h"
#include "l10n.h"
#include "gametext.h"
#include "gametext_live.h"
#include "hw.h"
#include "netplay.h"
#include "photo.h"
#include "uihooks.h"

extern DialogWindow gDialogWindows[4];
extern s32 fieldMapNumber;
extern DialogWindow18* battleEventVar1;
extern DialogWindow18 worldmapExitDialogWindow, worldmapInfoDialogWindow;

void presentNotice(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void presentNoticeValue(const char* fmt, const char* value, const char* why);

#define PAD_L2 0x0001u
#define PAD_R2 0x0002u
#define PAD_SQUARE 0x0080u
#define PAD_SELECT 0x0100u
#define PAD_START 0x0800u

/* The touch pad asks every frame. Read the settings and check the files
 * once, then again when a setting changes or F1 reads the sources again. */
static struct {
    unsigned revision;
    const char* source;
    int checked;
    GameControl control, swap;
    unsigned last, taken; /* the live pad and the swap buttons still held */
} second;

void secondTextRefresh(void) {
    second.source = NULL;
}

static int imageHere(const char* key) {
    const char* path = settingsGet(key);
    return path && *path && SDL_GetPathInfo(path, NULL);
}

static int sourceHere(const char* s) {
    if (!strcmp(s, "disc")) return 1;
    if (!strcmp(s, "other")) return gameTextOtherDiscs() != 0;
    if (!strcmp(s, "image")) return imageHere("text_image1") || imageHere("text_image2");
    if (strncmp(s, "pack:", 5)) return 0;
    const char* dir = gtPackDir();
    const char* id = s + 5;
    char path[4096];
    if (!dir || !*id || strlen(id) >= 64 || strstr(id, "..") || strpbrk(id, "/\\")) return 0;
    int n = snprintf(path, sizeof path, "%s/%s/pack.ini", dir, id);
    return n > 0 && n < (int)sizeof path && SDL_GetPathInfo(path, NULL);
}

const GameControl* secondTextControl(void) {
    if (second.revision != settingsRevision() || !second.source) {
        settingsDescribe("text_second", "text_second: hold a button to read the line in another language "
                                        "(empty: off, default; disc, other, image or pack:<id>)");
        settingsDescribe("text_second_button", "text_second_button: a pad button or a chord joined by + "
                                               "(l1, r1, l2, r2, select), or none (default r2)");
        settingsDescribe("text_second_key", "text_second_key: the second language on the keyboard "
                                            "(default T; Shift+, Ctrl+, Alt+ or none)");
        settingsDescribe("text_swap_button", "text_swap_button: swap the two languages (default select+triangle; "
                                             "l1, r1, l2, r2, select, triangle joined by +, or none)");
        settingsDescribe("text_swap_key", "text_swap_key: swap the two languages (default Ctrl+T; "
                                          "Shift+, Ctrl+, Alt+ or none)");
        const char* source = settingsGet("text_second");
        second.source = source ? source : "";
        second.checked = 0;
        second.control = gameControlParse(settingsGet("text_second_key"), settingsGet("text_second_button"),
                                          "T", PAD_R2);
        second.swap = gameControlParse(settingsGet("text_swap_key"), settingsGet("text_swap_button"),
                                       "Ctrl+T", CONTROL_SWAP);
        second.revision = settingsRevision();
    }
    return &second.control;
}

int secondTextImageFree(void) {
    for (int c = 0; c < GT_CATEGORIES; c++)
        if (gameTextSourceIs(c, "image")) return 0;
    return 1;
}

const char* secondTextSource(void) {
    secondTextControl();
    const char* source = second.source;
    if (!*source || gameTextSourceIs(GT_DIALOGUE, source)) return "";
    if (!strcmp(source, "image") && !secondTextImageFree()) return "";
    /* Looking up a shortcut alone need not open disc images. */
    if (!second.checked) {
        second.checked = 1;
        if (!sourceHere(source)) second.source = "";
    }
    return second.source;
}

/* ---- the windows ---- */

/* The printer's place. 0x80: inside a name or a number, which the text goes on behind. */
static const u8* printerAt(const DialogWindow18* p) {
    return p->m10_flags & 0x80 ? p->m20_savedString : p->m1C_currentStringToPrint;
}

static int printerRests(const DialogWindow18* p) {
    return (p->m10_flags & 8) != 0 || p->m6C_autoClose != 0;
}

/* The start of a text that was open in a loaded state (no note of it: gameTextWindowStart). */
static const u8* startAgain(const DialogWindow18* p) {
    return p->m10_flags & 4 ? gameTextStartAround(printerAt(p), printerRests(p)) : NULL;
}

/* What the window's text part says itself. */
static int textOf(const DialogWindow18* p, const u8* start, SecondWindow* w) {
    if (start == NULL || !(p->m10_flags & 4)) return 0; /* 4: it has a text, printing or finished */
    w->line = gameTextWindowLine(p, start, &w->table);
    if (w->line < 0) return 0;
    w->text = p;
    for (int i = 0; i < 4; i++) w->values.m70_vars[i] = p->m70_vars[i];
    w->values.m80_stringRef = p->m80_stringRef;
    w->x = p->m4_x;
    w->y = p->m6_y;
    w->rows = p->mC_height;
    w->lineHeight = p->m14_lineHeight;
    w->waits = gameTextWaits(start, printerAt(p), printerRests(p), &w->waitsBefore);
    return 1;
}

/* A picture among the letters, if it stands in the window: the half of its drawing that is not in use yet may be
 * anywhere. Two that touch are one. */
static void mark(SecondWindow* w, int x, int y, int width, int height) {
    if (width <= 0 || height <= 0 || width > 32 || height > 32 || x < w->left - 4 || x > w->right || y < w->top - 4 ||
        y + height > w->bottom + 4) return;
    int k = 0;
    for (; k < SECOND_MARKS && w->mark[k].right > w->mark[k].left; k++) {
        if (x > w->mark[k].right || y > w->mark[k].bottom || x + width < w->mark[k].left || y + height < w->mark[k].top) continue;
        if (x < w->mark[k].left) w->mark[k].left = x;
        if (y < w->mark[k].top) w->mark[k].top = y;
        if (x + width > w->mark[k].right) w->mark[k].right = x + width;
        if (y + height > w->mark[k].bottom) w->mark[k].bottom = y + height;
        return;
    }
    if (k == SECOND_MARKS) return;
    w->mark[k].left = x;
    w->mark[k].top = y;
    w->mark[k].right = x + width;
    w->mark[k].bottom = y + height;
}

extern s16 dialogWindowVramRects[19 * 4]; /* the hand's four pictures from the eighth */

static int roomText(int i, SecondWindow* w) {
    enum { MARGIN = 3, FACE = 0x44 }; /* the frame's line; the portrait's room at its side */
    const DialogWindow* d = &gDialogWindows[i];
    if (d->m40E_state != 0 || d->m408_openAnimationCounter != 0 || !textOf(&d->m18_text, d->mA8_dialogPointer, w)) return 0;
    const DialogWindowFrame* f = &d->mAC_frame;
    int face = d->m494_hasPortrait == 1, faceRight = face && (d->m40C_flags & 0x20);
    /* The text's width is the whole window's in the game, whatever stands beside it; the frame has room for a unit more. */
    w->units = (f->m0_x + f->m4_width - 4 - (faceRight ? FACE : 0) - w->x) / 4;
    int dx = pcFieldDialogDx(i);
    w->moved = dx;
    w->x += dx;
    w->left = dx + f->m0_x + (face && !faceRight ? FACE : MARGIN);
    w->right = dx + f->m0_x + f->m4_width - (faceRight ? FACE : MARGIN);
    w->top = f->m2_y + MARGIN;
    w->bottom = f->m2_y + f->m6_height - MARGIN;
    /* The game draws each of them in two halves by turns: the screen has the one or the other. */
    const SPRT* marks[2] = {d->m3C4_waitIcon.m1C_sprt, d->m37C_cursor.m20_sprt};
    for (int k = 0; k < 4; k++) {
        const SPRT* p = marks[k / 2] + k % 2;
        if ((k / 2 ? d->m37C_cursor.m0_state : d->m3C4_waitIcon.m0_state) == 0) mark(w, p->x0 + dx, p->y0, p->w, p->h);
    }
    if (d->m37C_cursor.m0_state == 0 && d->m410_priority == 0) { /* as the game draws the hand */
        const s16* picture = &dialogWindowVramRects[8 * 4];
        w->choice = d->m37C_cursor.m4_numMaxMultiChoiceSelection;
        w->chosen = d->m37C_cursor.m6_currentMultiChoiceSelection;
        w->under = gameTextLinesUnder(d->mA8_dialogPointer, w->rows, d->m37C_cursor.m2_startOfMultiChoice + w->choice - 1);
        w->hand.x = dx + f->m0_x + (face && !faceRight ? 0x5A : 0x16);
        w->hand.w = marks[1]->w;
        w->hand.h = marks[1]->h;
        w->hand.page[0] = 0x280 * 4 + (picture[0] & 0xFF); /* its texture page's corner, and the window in it */
        w->hand.page[1] = 0x100 + (picture[1] & 0xFF);
        w->hand.clut[0] = 0x100;
        w->hand.clut[1] = 0xF6;
    }
    return w->units >= 3 && w->rows >= 1;
}

/* The game keeps one kind on top; else the last one opened is in front. */
static int inFront(int over, int under) {
    const DialogWindow *a = &gDialogWindows[over], *b = &gDialogWindows[under];
    if ((a->m412_onTop != 0) != (b->m412_onTop != 0)) return a->m412_onTop != 0;
    return a->m410_priority < b->m410_priority;
}

/* Does an open window lie on another one? */
static int covers(int over, int under) {
    if (over == under || gDialogWindows[over].m40E_state == -1 || !inFront(over, under)) return 0;
    const DialogWindowFrame *f = &gDialogWindows[over].mAC_frame, *g = &gDialogWindows[under].mAC_frame;
    int left = f->m0_x + pcFieldDialogDx(over), right = g->m0_x + pcFieldDialogDx(under);
    return left < right + g->m4_width && right < left + f->m4_width && f->m2_y < g->m2_y + g->m6_height &&
           g->m2_y < f->m2_y + f->m6_height;
}

static int roomTexts(SecondWindow* out) {
    int order[4] = {0, 1, 2, 3}, count = 0;
    for (int i = 1; i < 4; i++) {
        for (int k = i; k > 0 && inFront(order[k], order[k - 1]); k--) {
            int swap = order[k];
            order[k] = order[k - 1];
            order[k - 1] = swap;
        }
    }
    for (int i = 0; i < 4; i++) {
        int covered = 0;
        for (int k = 0; k < 4; k++) covered |= covers(k, order[i]);
        SecondWindow w = {0};
        if (!covered && roomText(order[i], &w)) out[count++] = w;
    }
    return count;
}

/* The battle's "go on" sign, which is one of the pictures of its cursor. */
static void battleSign(SecondWindow* w) {
    if (!battleVar0 || !battleVar1->m9E_render27C8 || !battleVar1->mCF_isWaitingForInput) return;
    for (int i = 0; i < 2 * battleVar1->m100_countOf27C8 && i < 8; i++) {
        const POLY_FT4* p = &battleVar0->m27C8_selectionCursor[i / 2][i % 2];
        const int x[4] = {p->x0, p->x1, p->x2, p->x3}, y[4] = {p->y0, p->y1, p->y2, p->y3};
        int left = x[0], top = y[0], right = x[0], bottom = y[0];
        for (int k = 1; k < 4; k++) {
            if (x[k] < left) left = x[k];
            if (x[k] > right) right = x[k];
            if (y[k] < top) top = y[k];
            if (y[k] > bottom) bottom = y[k];
        }
        mark(w, left, top, right - left, bottom - top);
    }
}

/* battleEvent_DisplayDialog has already moved x past a portrait on the
 * left. At either end it allows 12 pixels, of which a portrait takes 4
 * and setupWindowSize2's rounding to an odd width can take 4 more. */
static int battleText(SecondWindow* w) {
    if (!battleVar1 || !battleVar1->mC9_dialog || !battleEventVar1) return 0;
    const DialogWindow18* p = battleEventVar1;
    const u8* start = gameTextWindowStart(p, NULL);
    if (!textOf(p, start ? start : startAgain(p), w) || w->table != SECOND_BATTLE) return 0;
    w->units = p->mA_width1;
    w->left = w->x - 4;
    w->right = w->x + w->units * 4 + 4;
    w->top = w->y - 4;
    w->bottom = w->y + w->rows * w->lineHeight + 4;
    battleSign(w);
    return w->units >= 3 && w->rows >= 1;
}

/* Two windows at the same place. The most recently started text that
 * is still there wins, even when it is a prompt we cannot translate. */
static int placeText(SecondWindow* w) {
    const DialogWindow18 *name = &worldmapExitDialogWindow, *info = &worldmapInfoDialogWindow;
    int nameAge, infoAge;
    const u8* a = name->m10_flags & 4 ? gameTextWindowStart(name, &nameAge) : NULL;
    const u8* b = info->m10_flags & 4 ? gameTextWindowStart(info, &infoAge) : NULL;
    if (!a && !b) { /* a state was loaded since: with both there, which one is on top is not known */
        if (name->m10_flags & info->m10_flags & 4) return 0;
        a = startAgain(name);
        b = startAgain(info);
    }
    if (b && (!a || infoAge < nameAge)) {
        if (!textOf(info, b, w) || w->table != SECOND_PLACE) return 0;
        w->units = info->mA_width1;
        /* Inside worldmap_taskInfoDialog_init's background, leaving its frame. */
        w->left = 0x98 + 3;
        w->right = 0x128 - 3;
        w->top = 0x70 + 3;
        w->bottom = 0xB4 - 3;
        return w->units >= 3 && w->rows >= 1;
    }
    if (!textOf(name, a, w) || w->table != SECOND_PLACE || w->rows != 1 || !name->m28_perLineBuffer) return 0;
    w->boxless = 1;
    w->units = 60; /* one row, narrowed to fit both names after setting the pages */
    w->left = w->x - 4;
    w->right = w->x + name->m28_perLineBuffer[0].m58_widthDiv4 * 4 + 4;
    w->top = w->y - 4;
    w->bottom = w->y + w->lineHeight + 4;
    return 1;
}

int secondTextFind(SecondWindow out[SECOND_WINDOWS]) {
    memset(out, 0, SECOND_WINDOWS * sizeof *out);
    switch (pcWideGetMode()) {
    case PC_WIDE_FIELD: return roomTexts(out);
    case PC_WIDE_BATTLE: return battleText(out);
    case PC_WIDE_WORLDMAP: return placeText(out);
    default: return 0;
    }
}

/* ---- the press ---- */

static int available(void) {
    return secondTextSource()[0] != '\0' && !netplayActive() && pcMinigameMatch(NULL) == -1 && !hwInWorld() &&
           !photoActive();
}

int secondTextReady(void) {
    SecondWindow w[SECOND_WINDOWS];
    return available() && secondTextFind(w) > 0;
}

/* Standalone control tests can link without the game's printer. */
extern void gtLiveSwap(const void*, int, int, const char*, const char*) __attribute__((weak));

static void swapLanguages(void) {
    /* Capture window identities before the setting change. The swap
     * releases the previous text_second string, even on the way back. */
    SecondWindow windows[SECOND_WINDOWS];
    int count = gtLiveSwap ? secondTextFind(windows) : 0;
    char source[80];
    if (SDL_strlcpy(source, secondTextSource(), sizeof source) >= sizeof source || !gameTextSwapLanguage(source)) {
        presentNotice(N_("Language settings are locked"));
        return;
    }
    for (int i = 0; i < count; i++)
        gtLiveSwap(windows[i].text, windows[i].table, windows[i].line, source, settingsGet("text_second"));
    char name[200];
    uiTextLanguageName(name, sizeof name);
    presentNoticeValue(N_("Game text: %s"), name, NULL);
}

unsigned secondTextSwapButton(void) {
    return available() && !uiTextSwapBlocked() ? second.swap.button : 0;
}

unsigned secondTextSwapPad(unsigned buttons) {
    unsigned down = buttons & ~second.last;
    second.last = buttons;
    second.taken &= buttons;
    if (buttons & PAD_START) return second.taken = 0; /* soft reset */
    if (!down) return second.taken;
    unsigned chord = secondTextSwapButton();
    /* Triangle first belongs to the game. Select alone may be a binding,
     * but as a modifier it must be down by the time its partner goes down. */
    unsigned trigger = chord & CONTROL_TRIANGLE ? CONTROL_TRIANGLE : chord == PAD_SELECT ? chord : chord & ~PAD_SELECT;
    if ((down & trigger) && (buttons & chord) == chord) {
        swapLanguages();
        second.taken |= chord;
    }
    return second.taken;
}

static struct {
    int windows[SECOND_WINDOWS][10]; /* as the game has them */
    int x, y;                       /* the picture on the screen: its place in the video memory */
    int pictures, vblanks;          /* since they are so */
    int asked;
} settled;

/* The screen shows a change of the hand's in the third picture after it, the other changes sooner. */
enum { SETTLED_PICTURES = 3, SETTLED_VBLANKS = 16 }; /* the vblanks: where no new picture comes */

void secondTextWatch(void) {
    if (secondTextSource()[0] == '\0') {
        settled.pictures = settled.vblanks = 0;
        return;
    }
    int now[SECOND_WINDOWS][10] = {0};
    SecondWindow w[SECOND_WINDOWS];
    const int count = secondTextFind(w);
    for (int i = 0; i < count; i++) {
        const DialogWindow18* d = w[i].text;
        const int is[10] = {w[i].table * 0x10000 + w[i].line, w[i].waits, w[i].waitsBefore, d->m16_firstLine,
                           w[i].choice, w[i].chosen, /* its hand */
                           w[i].left - w[i].moved, w[i].top, w[i].right - w[i].moved, w[i].bottom};
        memcpy(now[i], is, sizeof is);
    }
    int x, y;
    displayPlace(&x, &y);
    if (settled.vblanks < SETTLED_VBLANKS) settled.vblanks++;
    if (settled.pictures < SETTLED_PICTURES) settled.pictures += x != settled.x || y != settled.y;
    settled.x = x;
    settled.y = y;
    if (memcmp(now, settled.windows, sizeof now)) {
        memcpy(settled.windows, now, sizeof now);
        settled.pictures = settled.vblanks = 0;
    }
}

int secondTextSettled(void) {
    if (settled.pictures < SETTLED_PICTURES && settled.vblanks < SETTLED_VBLANKS && settled.asked++ < 30) return 0;
    settled.asked = 0;
    return 1;
}

/* A chord completes in either order. Keep Select's other actions and the
 * game's L2+R2 and Square+R2. On the world map the ship's throttle
 * can also be Triangle, and R2 with it is reverse. */
unsigned secondTextPad(unsigned buttons, unsigned stepped) {
    static unsigned last, taken;
    unsigned down = buttons & ~last;
    last = buttons;
    if (taken && (buttons & taken) == taken) return taken;
    taken = 0;
    /* Keep following the real edges through a swap. Releasing Select
     * with R2 still down must not count as a fresh press of R2. */
    if (!down || second.taken) return 0;
    unsigned chord = secondTextControl()->button;
    /* See the real edges even when a speed step already used this press. */
    if ((stepped & chord) || !(down & chord) || (buttons & chord) != chord || (buttons & PAD_START)) return 0;
    unsigned extra = buttons & ~chord;
    if ((extra & PAD_SELECT) || ((chord & PAD_R2) && (extra & (PAD_L2 | PAD_SQUARE)))) return 0;
    if ((chord & PAD_R2) && (extra & CONTROL_TRIANGLE) && pcWideGetMode() == PC_WIDE_WORLDMAP) return 0;
    if (!secondTextReady()) return 0;
    uiRequestSecondText();
    return taken = chord;
}

int secondTextHoldsSelect(void) {
    return available() && (secondTextControl()->button & PAD_SELECT) != 0;
}

int secondTextKey(int scancode, int mod) {
    if (mod & SDL_KMOD_GUI) return 0;
    const GameControl* peek = secondTextControl();
    if (gameControlKey(&second.swap, scancode, mod)) {
        if ((second.last & PAD_START) || !available() || uiTextSwapBlocked()) return 0;
        swapLanguages();
        return 1;
    }
    if (!gameControlKey(peek, scancode, mod) || !secondTextReady()) return 0;
    uiRequestSecondText();
    return 1;
}

/* ---- the line ---- */

/* Once a room, whatever the reason. */
static void missing(int disc, int room, int line, SecondReason reason) {
    static int saidDisc, saidRoom = -1;
    if (saidDisc == disc && saidRoom == room) return;
    saidDisc = disc;
    saidRoom = room;
    (void)line;
    if (reason == SECOND_SCRIPTS_DIFFER) presentNotice(N_("This room is not the same in the other release"));
    else presentNotice(N_("This line is not in the second language"));
}

/* Cover the game's name and the widest page of its counterpart. Start
 * where the game did, moving left only for a translation that would run
 * off the right edge of the 320-pixel picture. */
static void namePanel(SecondWindow* w, const SecondPages* pages) {
    int units = (w->right - w->x - 4) / 4;
    for (int i = 0; i < pages->count; i++) {
        const SecondPage* page = pages->pages + i;
        const SecondPlace* last = pages->places + page->first + page->count - 1;
        int end = last->x + pages->line->items[last->item].width;
        if (end > units) units = end;
    }
    if (units > w->units) units = w->units;
    w->units = units;
    if (w->x + units * 4 + 4 > 320) w->x = 320 - units * 4 - 4;
    w->left = w->x - 4;
    w->right = w->x + units * 4 + 4;
}

/* The window's own copy of what the reader and the setter keep for one line only. */
static int keep(int slot, SecondPages* pages) {
    static struct {
        SecondLine line;
        void* memory;
    } kept[SECOND_WINDOWS];
    const SecondLine* line = pages->line;
    const SecondPage* last = &pages->pages[pages->count - 1];
    const size_t items = (size_t)line->count * sizeof *line->items, page = (size_t)pages->count * sizeof *pages->pages;
    const size_t places = (size_t)(last->first + last->count) * sizeof *pages->places;
    char* memory = realloc(kept[slot].memory, items + page + places); /* in the order of their alignment */
    if (memory == NULL) return 0;
    kept[slot].memory = memory;
    memcpy(memory, line->items, items);
    memcpy(memory + items, pages->pages, page);
    memcpy(memory + items + page, pages->places, places);
    kept[slot].line = *line;
    kept[slot].line.items = (const SecondItem*)memory;
    pages->line = &kept[slot].line;
    pages->pages = (const SecondPage*)(memory + items);
    pages->places = (const SecondPlace*)(memory + items + page);
    return 1;
}

static int makePages(const SecondLine* line, SecondView* v, int small) {
    const SecondWindow* w = &v->window;
    const int keep = w->choice > 0 ? w->choice + w->under : 0;
    if (small && !w->boxless) return gtPagesFit(line, w->units, w->rows, keep, &v->pages);
    return gtPagesMakeChoices(line, w->units, w->rows, keep, &v->pages);
}

/* setupMultiChoiceColor's, by which the printer multiplies the chosen line. */
static uint16_t chosenColor(uint16_t c) {
    static const int by[3] = {0xEF, 0x1E, 0xF0};
    int out = c & 0x8000;
    for (int i = 0; i < 3; i++) {
        int part = (c >> (5 * i) & 31) * by[i] / 128;
        out |= (part > 31 ? 31 : part) << (5 * i);
    }
    return (uint16_t)out;
}

int secondTextOpen(SecondView out[SECOND_WINDOWS], int small) {
    memset(out, 0, SECOND_WINDOWS * sizeof *out);
    const char* source = secondTextSource();
    if (source[0] == '\0' || gameTextSourceIs(GT_DIALOGUE, source)) return 0;
    SecondWindow found[SECOND_WINDOWS];
    int windows = secondTextFind(found), count = 0, disc = gtCurrentDisc(), missed = -1, room = 0;
    SecondReason reason = SECOND_OK;
    for (int i = 0; i < windows; i++) {
        SecondView* v = &out[count];
        SecondWindow* w = &v->window;
        *v = (SecondView){.window = found[i], .chosenPage = -1};
        /* One missing-line notice per screen outside a room. */
        room = w->table == SECOND_ROOM ? (int)(fieldMapNumber & 0x3FFF) : -w->table - 1;
        SecondLine line;
        int read = w->table == SECOND_ROOM ? gameTextSecondLine(source, disc, room, w->line, &w->values, &line)
                                           : gameTextSecondTable(source, w->table, w->line, &w->values, &line);
        if (!read || !makePages(&line, v, small) || !keep(count, &v->pages)) {
            if (missed < 0) missed = w->line, reason = line.reason;
            continue;
        }
        if (w->boxless) namePanel(w, &v->pages);
        v->body = fontPalettes[1];
        v->outline = fontPalettes[2];
        v->first = gtPagesFirst(&v->pages, w->waitsBefore, w->waits);
        int page, first, last;
        if (w->choice > 0 && gtPagesLine(&v->pages, w->choice - 1 - w->chosen + w->under, &page, &first, &last)) {
            v->first = v->chosenPage = page;
            v->chosenRow = first;
            v->chosenEnd = last;
            v->chosenBody = chosenColor(v->body);
            v->chosenOutline = chosenColor(v->outline);
        }
        count++;
    }
    if (count == 0 && missed >= 0) missing(disc, room, missed, reason);
    memset(out + count, 0, (size_t)(SECOND_WINDOWS - count) * sizeof *out);
    return count;
}
