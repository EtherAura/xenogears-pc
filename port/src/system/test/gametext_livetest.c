#include <stdio.h>
#include <string.h>
#include "common.h"
#include "field/field.h"
#include "pc_gametext.h"
#include "pc_glyph.h"
#include "system/gametext_live.h"

static SecondItem items[GT_LIVE_MAX];
static GtLivePlace places[GT_LIVE_MAX];
static GtLayout layout;
static int count;

static int plan(const char* text, int width, int unspaced) {
    count = (int)strlen(text);
    for (int i = 0; i < count; i++) {
        items[i] = (SecondItem){.width = 2, .character = text[i]};
        if (text[i] == '\n') items[i].kind = SECOND_NEWLINE;
        else if (text[i] != ' ') items[i].rows[4] = 0x7C;
    }
    return gtLivePlan(items, count, unspaced, width, width, &layout, places);
}

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "line %d: %s\n", __LINE__, #c); return 1; } } while (0)

/* Use the game's window and the actual two-plane image upload. The script
 * feeds native cursor steps here so the checks do not need a disc or GPU. */
DialogWindow gDialogWindows[4];
s32 fieldMapNumber;
u16 textSpriteMode0 = 123, textSpriteMode1 = 456;
unsigned gtLiveGeneration;
static int table = SECOND_ROOM, page, skip, uploads;
static int swapping, online;
int pcGameTextDiscDialogue(void) { return online; }
int gameTextPackLayout(int c, GtLayout* l) { return 0; }
static u8 start[2];
static u16 vram[4 * 13 * 64];

static int ticks, held;
void hwSafePoint(void) { if (!held) ticks++; }
void hwClockHold(int on) { held += on ? 1 : -1; }
void LoadImage(RECT* r, void* data) {
    hwSafePoint();
    uploads++;
    memcpy(vram + r->y * r->w, data, r->w * r->h * sizeof *vram);
}
void pcGlyphClearRAM(const void* image, int bytes, unsigned planes) {}
void pcGlyphProportional(const void* image, int stride, int x, int width, int odd, const unsigned char* indices) {}
int gtCurrentDisc(void) { return 1; }
int gtLiveSource(const u8* s, char source[80], GtLayout* l) { *l = layout; return !skip; }
s32 pcGameTextPrintWidth(const void* w, s32 width) { return width; }
const u8* gameTextWindowStart(const void* w, int* age) { return start; }
const u8* gameTextStartAround(const u8* at, int resting) { return start; }
int gameTextWaits(const u8* s, const u8* at, int resting, int* before) { *before = page; return 1; }
int gtLiveWindowLine(const void* w, const u8* s, int* kind) { *kind = table; return 0; }
int gameTextSecondLine(const char* src, int disc, int room, int line, const SecondValues* v, SecondLine* out) {
    if (swapping) {
        static SecondItem text[16];
        int jp = !strcmp(src, "other");
        if (!jp && strcmp(src, "disc")) return 0;
        int n = jp ? 4 : 8;
        for (int i = 0; i < n; i++)
            text[i] = (SecondItem){.width = jp ? 3 : 2, .rows = {jp ? 0xA5 : 0x3E}};
        if (swapping == 2 && jp) {
            text[1] = (SecondItem){.kind = SECOND_NEWLINE};
        } else {
            text[n++] = (SecondItem){.kind = SECOND_WAIT};
            text[n++] = text[0];
        }
        *out = (SecondLine){.items = text, .count = n, .unspaced = jp};
        return 1;
    }
    *out = (SecondLine){.items = items, .count = count};
    return 1;
}
int gameTextSecondTable(const char* src, int kind, int line, const SecondValues* v, SecondLine* out) {
    return gameTextSecondLine(src, 1, 0, line, v, out);
}

s32 pcGameTextBoxWidth(u8* t, s32 line, s32 width, s32 most, s32 battle) {
    SecondLine all = {.items = items, .count = count};
    int wanted = gtLiveNeed(&all, width, &layout);
    return wanted > most ? width : wanted;
}

static int room(void) {
    /* Four alignment spaces for the choice hand. The long answer is
     * twenty-eight units plus its inset. Both answers stay on their rows. */
    CHECK(plan("Go?\n    Reinforcements\n    No", 21, 0));
    for (int i = 0; i < 4; i++) gDialogWindows[i].m40E_state = -1;
    DialogWindow* other = &gDialogWindows[1];
    other->m40E_state = 0;
    other->mAC_frame = (DialogWindowFrame){.m0_x = 212, .m2_y = 8, .m4_width = 96, .m6_height = 72};
    int x = 108;
    CHECK(pcGameTextRoomWidth && pcGameTextRoomWidth(NULL, 1, 0, &x, 16, 21, 4, 0) == 36);
    CHECK(x == 52 && x + 16 + 36 * 4 == other->mAC_frame.m0_x);
    CHECK(gtLivePlan(items, count, 0, 21, 36, &layout, places));
    CHECK(places[8].row == 1 && places[8].x == 32);
    CHECK(places[count-2].row == 2 && places[count-2].x == 32);
    other->mAC_frame.m0_x = 168;
    x = 60;
    CHECK(pcGameTextRoomWidth(NULL, 1, 0, &x, 16, 21, 4, 0) == 21 && x == 60);
    other->mAC_frame.m2_y = 100;
    CHECK(pcGameTextRoomWidth(NULL, 1, 0, &x, 16, 21, 4, 0) == 36 && x == 60);
    other->mAC_frame.m2_y = 8;
    other->mAC_frame.m0_x = 12;
    x = 132;
    CHECK(pcGameTextRoomWidth(NULL, 1, 0, &x, 16, 21, 4, 0) == 36 && x == 132);
    x = 100;
    CHECK(pcGameTextRoomWidth(NULL, 1, 0, &x, 16, 21, 4, 0) == 21 && x == 100);
    return 0;
}

/* The opening battle reserves six printer rows behind a four-row
 * frame. Rewrapping the last word must not put it under the border. */
static int battleScroll(void) {
    DialogWindow18Line lines[6] = {0};
    DialogWindow18 w = {.mA_width1 = 31, .mC_height = 6, .m12_widthPadded = 34, .m28_perLineBuffer = lines,
                        .m1C_currentStringToPrint = start, .m10_flags = 8, .m14_lineHeight = 14, .m16_firstLine = 4};
    for (int i = 0; i < 6; i++) {
        lines[i].m50_rect.w = 34;
        lines[i].m50_rect.h = 13;
        lines[i].m58_widthDiv4 = 31;
    }
    layout = (GtLayout){0};
    table = SECOND_BATTLE;
    CHECK(plan("Fei\nI guess...\nthere's no choice...\nbut to fight...!", 31, 0));
    CHECK(places[count - 1].row == 5);
    pcGameTextLiveBegin(&w);
    int before = ticks;
    CHECK(pcGameTextLiveImage(&w));
    pcGameTextLiveDraw(&w);
    CHECK(ticks == before + 1 && w.mC_height == 6 && w.m16_firstLine == 4);
    CHECK(lines[1].m58_widthDiv4 == 18); /* last visible row, nine letters */
    CHECK(!lines[2].m58_widthDiv4 && !lines[3].m58_widthDiv4);
    s32 x = 0, y = 0;
    pcGameTextLiveArrow(&w, &x, &y);
    CHECK(x == 72 && y == 3 * 14);
    return 0;
}

static int window(void) {
    memset(vram, 0, sizeof vram);
    DialogWindow* d = gDialogWindows;
    DialogWindow18* w = &d->m18_text;
    DialogWindow18Line lines[4] = {0};
    *w = (DialogWindow18){.mA_width1 = 25, .mC_height = 4, .m12_widthPadded = 36, .m28_perLineBuffer = lines,
                         .m1C_currentStringToPrint = start, .m68_charsPerStep = 1, .m10_flags = 4, .m84_delay = 7};
    for (int i = 0; i < 4; i++) {
        lines[i].m50_rect.w = 36;
        lines[i].m50_rect.h = 13;
    }
    layout = (GtLayout){0};
    CHECK(plan("Fei\nReinforcements,\nhuh?!", 25, 0));
    CHECK(gtLivePlan(items, count, 0, 25, 33, &layout, places));
    items[count++] = (SecondItem){.kind = SECOND_WAIT};
    items[count++] = items[0];
    table = SECOND_BATTLE;
    pcGameTextLiveBegin(w);
    for (int i = 0; i < count - 2; i++) {
        w->m18_lineCount = places[i].nativeRow;
        w->m0_cursorX = places[i].nativeEnd;
        w->m2_cursorLine = w->m18_lineCount;
        DialogWindow18 before = *w;
        u16 old[sizeof vram / sizeof *vram];
        memcpy(old, vram, sizeof old);
        int sent = uploads, beforeTick = ticks;
        CHECK(pcGameTextLiveImage(w));
        CHECK(uploads == sent && !memcmp(old, vram, sizeof old));
        pcGameTextLiveDraw(w);
        CHECK(uploads > sent);
        CHECK(!held && ticks == beforeTick + 1); /* one game transfer, even for two displayed pairs */
        sent = uploads;
        pcGameTextLiveDraw(w);
        CHECK(uploads == sent); /* one upload per step, even on a delay */
        CHECK(!memcmp(w, &before, sizeof before)); /* all timing and cursor fields */
        for (int n = 0; n < (int)(sizeof vram / sizeof *vram); n++)
            CHECK((vram[n] & old[n]) == old[n]); /* nothing already printed moved */
        if (places[i].x >= 0)
            CHECK(lines[places[i].row].m58_widthDiv4 == (places[i].end + 3) / 4);
    }
    CHECK(uploads && lines[0].m5E_clut == textSpriteMode0 && lines[1].m5E_clut == textSpriteMode1);
    CHECK(lines[2].m50_rect.y == 13 && lines[3].m58_widthDiv4 == 0);
    w->m10_flags |= 8;
    w->m16_firstLine = 2;
    w->m14_lineHeight = 14;
    w->m4_x = 20;
    w->m6_y = 40;
    DialogWindow18 stopped = *w;
    CHECK(pcGameTextLiveImage(w));
    CHECK(!memcmp(w, &stopped, sizeof stopped)); /* arrow never moves the printer */
    s32 x = 0, y = 0;
    if (pcGameTextLiveArrow) pcGameTextLiveArrow(w, &x, &y);
    CHECK(x == 20 + 5 * 8 && y == 40 + 2 * 14); /* visible row, not the scrolling ring's slot */
    w->m16_firstLine = 0;
    page = 1;
    w->m10_flags = 4;
    pcGameTextLiveBegin(w);
    uploads = 0;
    CHECK(!pcGameTextLiveImage(w) && !uploads); /* next page stays native */
    page = 0;
    table = SECOND_ROOM;
    CHECK(plan("  ABCDEFGHIJKLMNOPQRST", 25, 0));
    d->m494_hasPortrait = 1;
    d->mAC_frame.m4_width = 16 + 68 + 88;
    for (int right = 0; right < 2; right++) {
        d->m40C_flags = right ? 0x20 : 0;
        w->m10_flags = 8;
        pcGameTextLiveBegin(w);
        CHECK(pcGameTextLiveImage(w));
        pcGameTextLiveDraw(w);
        CHECK(lines[0].m58_widthDiv4 <= 22 && lines[1].m58_widthDiv4 > 0);
        for (int y = 0; y < 13; y++)
            for (int x = 0; x < 4; x++) CHECK(!(vram[y * 36 + x] & 0x3333)); /* hand */
    }
    d->m494_hasPortrait = 0; /* sign */
    pcGameTextLiveBegin(w);
    CHECK(pcGameTextLiveImage(w));
    skip = 1;
    gtLiveGeneration++;
    CHECK(!pcGameTextLiveImage(w)); /* invalidate the cached plan on load */
    return 0;
}

static int swapWindow(void) {
    DialogWindow18Line lines[2] = {0};
    DialogWindow18 w = {.mA_width1 = 21, .mC_height = 2, .m12_widthPadded = 24, .m28_perLineBuffer = lines,
                        .m1C_currentStringToPrint = start, .m10_flags = 4, .m0_cursorX = 8, .m84_delay = 7};
    lines[0].m50_rect.w = 24;
    lines[0].m50_rect.h = 13;
    lines[1].m50_rect = lines[0].m50_rect;
    swapping = skip = 1;
    for (int kind = 0; kind < 2; kind++) {
        table = kind ? SECOND_BATTLE : SECOND_ROOM;
        page = uploads = 0;
        pcGameTextLiveBegin(&w);
        DialogWindow18 initial = w;
        int before = ticks;
        gtLiveSwap(&w, table, 0, "other", "disc");
        CHECK(!uploads); /* no VRAM transfer in the input callback */
        pcGameTextLiveDraw(&w);
        CHECK(uploads == 1 && lines[0].m58_widthDiv4 == 6); /* same half-page */
        CHECK(!memcmp(&initial, &w, sizeof w) && !held && ticks == before);
        w.m10_flags |= 8;
        CHECK(pcGameTextLiveImage(&w));
        pcGameTextLiveDraw(&w);
        CHECK(lines[0].m58_widthDiv4 == 12);
        u16 old[sizeof vram / sizeof *vram];
        memcpy(old, vram, sizeof old);
        DialogWindow18 waiting = w;
        gtLiveSwap(&w, table, 0, "disc", "other");
        pcGameTextLiveDraw(&w);
        CHECK(lines[0].m58_widthDiv4 == 16 && memcmp(old, vram, sizeof old));
        gtLiveSwap(&w, table, 0, "other", "disc");
        pcGameTextLiveDraw(&w);
        CHECK(!memcmp(old, vram, sizeof old) && !memcmp(&waiting, &w, sizeof w));
        page = 1; /* the script turns the page, keeping the chosen language */
        w.m1C_currentStringToPrint = start + 1;
        pcGameTextLiveBegin(&w);
        CHECK(pcGameTextLiveImage(&w));
        pcGameTextLiveDraw(&w);
        CHECK(lines[0].m58_widthDiv4 == 3);
        page = 0;
        w = initial;
        pcGameTextLiveBegin(&w);
        CHECK(!pcGameTextLiveImage(&w)); /* next line belongs to its own printer */
        online = 1;
        gtLiveSwap(&w, table, 0, "other", "disc");
        CHECK(!pcGameTextLiveImage(&w));
        online = 0;
        gtLiveSwap(&w, table, 0, "pack:missing", "disc");
        CHECK(!pcGameTextLiveImage(&w));

        /* Field 61: Citan's one Japanese page corresponds to two
         * English pages. Never replay the same paragraph at both waits
         * or drop the second paragraph in the other direction. */
        swapping = 2;
        pcGameTextLiveBegin(&w);
        w.m10_flags |= 8;
        gtLiveSwap(&w, table, 0, "other", "disc");
        pcGameTextLiveDraw(&w);
        CHECK(lines[0].m58_widthDiv4 == 3 && !lines[1].m58_widthDiv4);
        page = 1;
        w.m1C_currentStringToPrint = start + 1;
        pcGameTextLiveBegin(&w);
        CHECK(pcGameTextLiveImage(&w));
        pcGameTextLiveDraw(&w);
        CHECK(lines[0].m58_widthDiv4 == 6 && !lines[1].m58_widthDiv4);
        page = 0;
        w.m1C_currentStringToPrint = start;
        pcGameTextLiveBegin(&w);
        gtLiveSwap(&w, table, 0, "disc", "other");
        pcGameTextLiveDraw(&w);
        CHECK(lines[0].m58_widthDiv4 == 16 && lines[1].m58_widthDiv4 == 2);
        swapping = 1;
        w = initial;
    }
    return 0;
}

int main(void) {
    CHECK(plan("Fei\nReinforcements,\nhuh?!", 25, 0));
    SecondLine line = {.items = items, .count = count};
    CHECK(gtLiveNeed(&line, 25, &layout) == 30);
    CHECK(gtLivePlan(items, count, 0, 25, 33, &layout, places));
    CHECK(places[1].x == 8); /* unchanged letter spacing */
    CHECK(places[16].nativeRow == 2 && places[16].nativeEnd == 2);
    CHECK(places[16].row == 1 && places[18].row == 1);
    CHECK(!plan("Fei\nReinforcements,\nhuh?!", 25, 1));
    CHECK(!plan("A short line\n  Yes\n  No", 25, 0));
    CHECK(!plan("ok abcdefghijk", 13, 1));
    items[2].kind = SECOND_WAIT;
    line.count = count;
    CHECK(gtLiveNeed(&line, 13, &layout) == 22); /* reserve the next page's width before opening */
    line.unspaced = 1;
    CHECK(gtLiveNeed(&line, 13, &layout) == 13);
    CHECK(!plan("abcdef ghijk", 13, 0)); /* broke at a blank */
    CHECK(plan("ab cdefgh", 11, 0));
    CHECK(gtLivePlan(items, count, 0, 11, 12, &layout, places));
    CHECK(places[3].row == 1 && places[3].x == 0 && places[8].row == 1);
    CHECK(plan("  Choice\n  Answer", 15, 0));
    CHECK(gtLivePlan(items, count, 0, 15, 16, &layout, places));
    CHECK(places[2].x == 16 && places[11].x == 16);
    CHECK(plan("abcdefghijklmnopqrstuvwxyz", 11, 0));
    int marks = 0;
    for (int i = 0; i < count; i++) {
        CHECK(places[i].end <= 44);
        if (i && places[i].row != places[i-1].row) {
            CHECK(places[i-1].hyphen);
            marks++;
        }
    }
    CHECK(marks == 5);
    CHECK(plan("abcd", 3, 0));
    CHECK(places[0].hyphen == 4 && places[0].end == 12);
    CHECK(!plan("    exit", 9, 0));
    CHECK(plan("     exit", 9, 0));
    CHECK(gtLivePlan(items, count, 0, 9, 16, &layout, places));
    CHECK(places[5].row == places[8].row);
    CHECK(plan("       Label", 17, 0));
    CHECK(gtLivePlan(items, count, 0, 17, 18, &layout, places));
    CHECK(places[7].x == 32 && places[7].row == places[11].row);
    CHECK(plan(" abcde", 9, 0));
    CHECK(gtLivePlan(items, count, 0, 9, 10, &layout, places));
    CHECK(places[1].x == 0 && places[1].row == places[5].row);
    for (int i = 0; i < 8; i++) items[i] = (SecondItem){.width = 3, .rows = {0x7C}};
    CHECK(!gtLivePlan(items, 8, 0, 9, 9, &layout, places)); /* wide unmapped signs */
    for (int i = 0; i < 8; i++) items[i].rows[7] = items[i].rows[6] = items[i].rows[5] = 0x7C;
    CHECK(gtLivePlan(items, 8, 0, 9, 9, &layout, places)); /* wide letters in a changed alphabet */
    items[2].rows[0] = items[2].rows[5] = items[2].rows[6] = items[2].rows[7] = 0;
    items[7].character = 0x3002;
    CHECK(!gtLivePlan(items, 8, 0, 9, 9, &layout, places)); /* Japanese label with padding */
    CHECK(!plan("Press!button", 12, 0)); /* punctuation */
    CHECK(plan("doesn't,", 10, 0));
    CHECK(plan("abcdef-ghij", 12, 0));
    CHECK(gtLivePlan(items, count, 0, 12, 14, &layout, places));
    CHECK(places[6].row == places[5].row && !places[6].hyphen);
    CHECK(plan("-abcdefghij", 10, 0));
    CHECK(places[0].row == places[1].row);
    layout = (GtLayout){1, GT_WINDOWS_GROW, 1, 4};
    CHECK(!plan("ab cdefgh", 11, 0)); /* an existing pack word wrap */
    CHECK(!battleScroll());
    CHECK(!window());
    CHECK(!room());
    CHECK(!swapWindow());
    puts("live dialogue pages passed");
    return 0;
}
