/* Keep the script's printer in charge of the clock, including the steps
 * spent advancing a row. A translated page that needs a different break gets
 * its own display image. The original line in RAM, the speed, delays,
 * voice cues and the queue all continue to belong to the game. */
#include <string.h>
#include "common.h"
#include "field/field.h"
#define PC_GAMETEXT_DEFINE
#include "pc_gametext.h"
#include "pc_glyph.h"
#include "gametext_live.h"
#include "hw.h"

extern DialogWindow gDialogWindows[4];
extern s32 fieldMapNumber;

typedef struct {
    const DialogWindow18* window;
    unsigned generation;
    /* The swap changes what is drawn. The line first queued still sets
     * the pace, even if we swap back and forth several times. */
    char selected[80], printed[80];
    int refresh, table, line;
    int fixed, visible;
    int count, pending; /* number of letters for the next draw, -1 when current */
    SecondItem items[GT_LIVE_MAX];
    GtLivePlace places[GT_LIVE_MAX];
} LivePage;

/* Four room windows, the two place names or a battle window. A load
 * invalidates even a plan for the same address in the game's heap. */
static LivePage pages[8];
static unsigned nextPage;

/* Only the unobstructed part of the original 4:3 picture is available.
 * Preserve any existing overlap rather than increasing it. The frame
 * starts eight pixels above the script's y coordinate. */
s32 pcGameTextRoomWidth(u8* table, s32 line, s32 index, s32* x, s32 y, s32 width, s32 height, s32 portrait) {
    int left = 12, right = 308;
    for (int j = 0; j < 4; j++) {
        const DialogWindowFrame* f = &gDialogWindows[j].mAC_frame;
        if (j == index || gDialogWindows[j].m40E_state != 0 ||
            y - 8 >= f->m2_y + f->m6_height || y + 8 + height * 14 <= f->m2_y) continue;
        if (f->m0_x >= *x + width * 4 + 16) {
            if (right > f->m0_x) right = f->m0_x;
        } else if (f->m0_x + f->m4_width <= *x) {
            if (left < f->m0_x + f->m4_width) left = f->m0_x + f->m4_width;
        } else return width;
    }
    int wanted = pcGameTextBoxWidth(table, line, width - portrait, (right - left - 16) / 4 - portrait, 0) + portrait;
    if (wanted <= width) return width;
    if (*x + 16 + wanted * 4 > right) *x = right - 16 - wanted * 4;
    if (*x < left) *x = left;
    return wanted;
}

static LivePage* pageFor(const DialogWindow18* w) {
    for (int i = 0; i < 8; i++) if (pages[i].window == w) return pages + i;
    LivePage* p = &pages[nextPage++ % 8];
    p->window = w;
    p->selected[0] = 0;
    p->refresh = 0;
    p->generation = gtLiveGeneration - 1;
    return p;
}

void gtLiveSwap(const void* window, int table, int line, const char* source, const char* printed) {
    if (!window || !source || !*source || !printed || !*printed || pcGameTextDiscDialogue()) return;
    size_t selectedBytes = strlen(source) + 1, printedBytes = strlen(printed) + 1;
    LivePage* p = pageFor(window);
    if (selectedBytes > sizeof p->selected || printedBytes > sizeof p->printed) return;
    if (p->generation != gtLiveGeneration || !*p->selected) memcpy(p->printed, printed, printedBytes);
    memcpy(p->selected, source, selectedBytes);
    p->table = table;
    p->line = line;
    p->generation = gtLiveGeneration;
    p->refresh = 1; /* resolve at the next draw, never in the pad callback */
}

/* Share authored rows evenly first. Where one row must span two waits,
 * prefer a space to splitting a word. */
static int cut(const SecondItem* items, int n, int at, int parts) {
    if (!at) return 0;
    if (at >= parts) return n;
    int rows = 1;
    for (int i = 1; i + 1 < n; i++) rows += items[i].kind == SECOND_NEWLINE;
    if (rows >= parts) {
        int skip = rows * at / parts;
        for (int i = 1; i + 1 < n; i++)
            if (items[i].kind == SECOND_NEWLINE && !--skip) return i;
    }
    int middle = n * at / parts, reach = n / (2 * parts);
    for (int d = 0; d < reach; d++) {
        if (items[middle - d].character == ' ') return middle - d;
        if (items[middle + d].character == ' ') return middle + d;
    }
    return middle;
}

/* The printer's original waits cannot move. When two releases disagree
 * on their number, share one translation across consecutive waits, or
 * gather several translated paragraphs into a single scrolling page. */
static int part(const char* source, int table, int line, const SecondValues* values, int page, int slots,
                SecondLine* text) {
    if (table == SECOND_ROOM) {
        if (!gameTextSecondLine(source, gtCurrentDisc(), fieldMapNumber & 0x3FFF, line, values, text)) return 0;
    } else if (!gameTextSecondTable(source, table, line, values, text)) return 0;
    int pages = 1, first = 0;
    for (int i = 0; i + 1 < text->count; i++) {
        if (text->items[i].kind == SECOND_WAIT) pages++;
    }
    if (!slots) slots = pages;
    if (page >= slots) return 0;
    int from = page * pages / slots, to = (page + 1) * pages / slots;
    if (to <= from) to = from + 1;
    for (int p = 0; first < text->count && p < from; first++) {
        if (text->items[first].kind == SECOND_WAIT) p++;
    }
    int end = first;
    for (int p = from; end < text->count; end++) {
        int kind = text->items[end].kind;
        if (kind == SECOND_CLOSE || (kind == SECOND_WAIT && ++p == to)) break;
    }
    if (end <= first || end - first > GT_LIVE_MAX) return 0;
    if (pages < slots) {
        int lo = (from * slots + pages - 1) / pages, hi = (to * slots + pages - 1) / pages;
        int offset = cut(text->items + first, end - first, page - lo, hi - lo);
        end = first + cut(text->items + first, end - first, page + 1 - lo, hi - lo);
        first += offset;
        if (first < end && offset && (text->items[first].kind == SECOND_NEWLINE || text->items[first].character == ' '))
            first++;
        if (first >= end) return 0;
    }
    text->items += first;
    text->count = end - first;
    return pages;
}

static int needsPlan(const LivePage* p) {
    return p->refresh || p->generation != gtLiveGeneration || (*p->selected && pcGameTextDiscDialogue());
}

static void begin(LivePage* p, const DialogWindow18* w, int newPage) {
    if (p->generation != gtLiveGeneration || (*p->selected && pcGameTextDiscDialogue())) p->selected[0] = 0;
    p->count = 0;
    p->refresh = 0;
    p->pending = -1;
    p->generation = gtLiveGeneration;
    if (w->mC_height < 1 || w->m12_widthPadded > 259 || w->m12_widthPadded <= w->mA_width1) return;
    const u8* at = w->m10_flags & 0x80 ? w->m20_savedString : w->m1C_currentStringToPrint;
    int resting = (w->m10_flags & 8) || w->m6C_autoClose;
    const u8* start = gameTextWindowStart(w, NULL);
    if (!start) start = gameTextStartAround(at, resting);
    if (newPage && at == start) p->selected[0] = 0;
    if (!start) return;
    char source[80];
    GtLayout layout = {0};
    int table, line;
    if (*p->selected) {
        table = p->table;
        line = p->line;
        memcpy(source, p->selected, sizeof source);
        if (!strncmp(source, "pack:", 5)) gameTextPackLayout(GT_DIALOGUE, &layout);
    } else {
        if (!gtLiveSource(start, source, &layout)) return;
        line = gtLiveWindowLine(w, start, &table);
    }
    if (line < 0) return;
    SecondValues values;
    memcpy(values.m70_vars, w->m70_vars, sizeof values.m70_vars);
    values.m80_stringRef = w->m80_stringRef;
    SecondLine text;
    int width = pcGameTextPrintWidth(w, w->mA_width1), available = w->m12_widthPadded - 3;
    p->fixed = !layout.proportional;
    /* battleEvent_DisplayDialog caps the frame at four rows even
     * when the event reserves more lines for the printer. */
    p->visible = table == SECOND_BATTLE && w->mC_height > 4 ? 4 : w->mC_height;
    if (table == SECOND_ROOM) {
        for (int i = 0; i < 4; i++) {
            const DialogWindow* d = &gDialogWindows[i];
            if (w != &d->m18_text || d->m494_hasPortrait != 1) continue;
            /* Frame includes both borders and a 68-pixel portrait, on
             * either side. Grow windows already reserved it. */
            int space = (d->mAC_frame.m4_width - 16 - 68) / 4;
            if (space < available) available = space;
        }
    }
    int page, slots = 0, nativeCount = 0;
    gameTextWaits(start, at, resting, &page);
    static GtLivePlace original[GT_LIVE_MAX];
    if (*p->selected && strcmp(p->printed, source)) {
        slots = part(p->printed, table, line, &values, page, 0, &text);
        GtLayout native = {0};
        if (slots && !resting && gtLiveSwapPlan(text.items, text.count, text.unspaced, width, width, &native, original))
            nativeCount = text.count;
    }
    int pages = part(source, table, line, &values, page, slots, &text);
    if (!pages) return;
    if (!*p->selected && !gtLivePlan(text.items, text.count, text.unspaced, width, available, &layout, p->places)) return;
    memcpy(p->items, text.items, text.count * sizeof *p->items);
    if (*p->selected) {
        if (available > width) available = width;
        int joined = slots && pages > slots;
        if (joined) {
            for (int i = 0; i < text.count; i++)
                if (p->items[i].kind == SECOND_WAIT) p->items[i].kind = SECOND_NEWLINE;
        }
        if (!gtLiveSwapPlan(p->items, text.count, text.unspaced, width, available, &layout, p->places)) return;
        if (joined && !text.unspaced && p->places[text.count - 1].row >= p->visible) {
            /* Keep every glyph at its original size. Reflow the combined
             * paragraphs with the port's proportional spacing. */
            for (int i = 0; i < text.count; i++) {
                if (p->items[i].kind == SECOND_NEWLINE)
                    p->items[i] = (SecondItem){.width = 2, .character = ' '};
            }
            layout = (GtLayout){.proportional = 1, .spacing = 1, .space = 3};
            if (!gtLiveSwapPlan(p->items, text.count, 0, width, available, &layout, p->places)) return;
            p->fixed = 0;
        }
    }
    p->count = text.count;
    /* A half-printed English sentence should reveal half of its Japanese
     * counterpart. Never reposition the game's printer or replay a cue. */
    if (nativeCount) {
        for (int i = 0; i < p->count; i++) {
            int j = ((i + 1) * nativeCount - 1) / p->count;
            p->places[i].nativeRow = original[j].nativeRow;
            p->places[i].nativeEnd = original[j].nativeEnd;
        }
    }
}

void pcGameTextLiveBegin(void* window) {
    begin(pageFor(window), window, 1);
}

static void draw(u16* image, int stride, int odd, int x, const u16* rows, int fixed) {
    int first, last;
    uint8_t indices[14 * 13];
    if (!gtGlyphInk(rows, &first, &last)) return;
    if (fixed) x += first;
    gtDrawGlyph(image, stride, odd, x, rows, first, last, indices);
    pcGlyphProportional(image, stride, x, last - first + 3, odd, indices);
}

static int prefix(DialogWindow18* w) {
    LivePage* p = pageFor(w);
    if (needsPlan(p)) begin(p, w, 0);
    if (!p->count) return 0;
    int stop = (w->m10_flags & 8) || w->m6C_autoClose;
    int shown = 0;
    while (shown < p->count) {
        const GtLivePlace* a = &p->places[shown];
        if (!stop && (a->nativeRow > w->m18_lineCount ||
            (a->nativeRow == w->m18_lineCount && a->nativeEnd > w->m0_cursorX))) break;
        shown++;
    }
    p->pending = shown;
    return 1;
}

int pcGameTextLiveImage(void* window) {
    if (!prefix(window)) return 0;
    /* The printer would have made one LoadImage call here. Keep its
     * clock step, even if drawing the prefix takes several transfers. */
    hwSafePoint();
    return 1;
}

/* A scrolling window's slot in the line ring is not its screen row.
 * Leave both printer coordinates intact, even when waiting for input. */
void pcGameTextLiveArrow(void* window, s32* x, s32* y) {
    DialogWindow18* w = window;
    LivePage* p = pageFor(w);
    if (needsPlan(p)) prefix(w);
    if (!p->count || (!(w->m10_flags & 8) && !w->m6C_autoClose)) return;
    const GtLivePlace* last = &p->places[p->count - 1];
    int row = last->row < p->visible ? last->row : p->visible - 1;
    *x = w->m4_x + ((last->end + 3) / 4) * 4;
    *y = w->m6_y + row * w->m14_lineHeight;
}

/* The game queues sprites with the previous step's widths before it
 * prints another letter. With four-pixel cells the last sprite ends
 * exactly before the new letter. With proportional spacing it could
 * expose part of the next letter a frame early. Upload the prefix only
 * when its own sprites are about to be queued. */
void pcGameTextLiveDraw(void* window) {
    DialogWindow18* w = window;
    LivePage* p = pageFor(w);
    if (needsPlan(p)) prefix(w);
    if (!p->count || p->pending < 0) return;
    int shown = p->pending;
    p->pending = -1;
    int height = w->mC_height, stride = w->m12_widthPadded;
    int row = shown ? p->places[shown-1].row : 0;
    int top = row >= p->visible ? row + 1 - p->visible : 0;
    int i = 0;
    while (i < shown && p->places[i].row < top) i++;
    /* Each pair of rows shares a VRAM rectangle, one CLUT plane each.
     * Store them in the current order of the game's scrolling line ring. */
    u16 image[259 * 13];
    hwClockHold(1);
    for (int y = 0; y < height; y++) {
        DialogWindow18Line* l = &w->m28_perLineBuffer[(w->m16_firstLine + y) % height];
        l->m58_widthDiv4 = 0;
        if (y >= p->visible) continue;
        int odd = y & 1;
        if (!odd) {
            memset(image, 0, stride * 13 * sizeof *image);
            pcGlyphClearRAM(image, stride * 13 * sizeof *image, 3);
        }
        l->m50_rect.y = w->mE_vramY + y / 2 * 13;
        l->m5C_vramY = (u8)l->m50_rect.y;
        l->m5E_clut = odd ? textSpriteMode1 : textSpriteMode0;
        while (i < shown && p->places[i].row == y + top) {
            const GtLivePlace* a = &p->places[i];
            if (a->x >= 0) {
                draw(image, stride, odd, a->x, p->items[i].rows, p->fixed);
                if (a->hyphen) {
                    u16 dash[11] = {0};
                    dash[5] = ((1 << (a->hyphen - 2)) - 1) << 2;
                    draw(image, stride, odd, a->end - a->hyphen, dash, 0);
                }
                l->m58_widthDiv4 = (a->end + 3) / 4;
            }
            i++;
        }
        if ((odd || y + 1 == p->visible) && y - odd <= row - top) LoadImage(&l->m50_rect, image);
    }
    pcGlyphClearRAM(image, stride * 13 * sizeof *image, 3);
    hwClockHold(0);
}
