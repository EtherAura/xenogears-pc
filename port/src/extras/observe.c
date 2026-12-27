/* Bounded native observers. Storage is outside every game/sandbox module.
 * History copies only already printed pixels, including substitutions and
 * two-byte JP glyphs. It never decodes ahead or calls the text printer. */
#define PC_OBSERVE_DEFINE /* this file defines them: not weak here (include/pc_observe.h) */
#include "observe.h"
#include "pc_minigame.h"
#include "pc_photo.h"
#include "sandbox.h"
#include "system/hw.h"
#include "system/env.h"
#include "system/netplay.h"
#include "system/readlines.h"
#include "system/start.h"
#include "main/dialog.h"
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

typedef struct { XgHistory info; uint8_t* pixels; } History;
typedef struct { const void* window; int field, actor, dialog, x, line, row; uint64_t entry; } Window;
static Window windows[4];
static History history[XG_HISTORY_CAPACITY];
static XgTrace trace[XG_TRACE_CAPACITY];
static uint64_t traceSerial, historySerial;
static int traceCount, historyCount, traceOn, historyOn = 1, configured;
static void configure(void) {
    if (configured) return;
    configured = 1;
    traceOn = envFlagOr("XG_SCRIPT_TRACE", traceOn);
    historyOn = envFlagOr("XG_DIALOG_HISTORY", historyOn);
}
uint64_t xgObserveVblank(void) { return hwVSyncCount(); }
void xgTraceEnable(int on) { configure(); traceOn = on != 0; }
int xgTraceEnabled(void) { configure(); return traceOn; }
void xgTraceClear(void) { traceCount = 0; }
int xgTraceCount(void) { return traceCount; }
int xgTraceGet(int index, XgTrace* out) {
    if (!out || index < 0 || index >= traceCount) return 0;
    *out = trace[(traceSerial - (uint64_t)traceCount + (uint64_t)index) % XG_TRACE_CAPACITY];
    return 1;
}
void pcObserveOp(int field, int actor, int slot, int routine, int pc, int op, int ext) {
    if (pcPhotoDrawing()) return;
    configure();
    if (!traceOn || xgSandboxCurrent()) return;
    XgTrace* t = &trace[traceSerial % XG_TRACE_CAPACITY];
    *t = (XgTrace){++traceSerial, hwVSyncCount(), field, actor, slot, routine, pc, op, ext};
    if (traceCount < XG_TRACE_CAPACITY) traceCount++;
}
void xgHistoryEnable(int on) { configure(); historyOn = on != 0; }
int xgHistoryEnabled(void) { configure(); return historyOn; }
void xgHistoryClear(void) {
    for (int i = 0; i < XG_HISTORY_CAPACITY; i++) { free(history[i].pixels); memset(&history[i], 0, sizeof(history[i])); }
    historyCount = 0;
    for (int i = 0; i < 4; i++) windows[i].entry = 0;
}
int xgHistoryCount(void) { return historyCount; }
int xgHistoryGet(int index, XgHistory* out) {
    if (!out || index < 0 || index >= historyCount) return 0;
    *out = history[(historySerial - (uint64_t)historyCount + (uint64_t)index) % XG_HISTORY_CAPACITY].info;
    return 1;
}
static Window* find(const void* window) {
    for (int i = 0; i < 4; i++) if (windows[i].window == window) return &windows[i];
    return NULL;
}
extern u8* rawFieldDialogBundle;      /* src/field: the room's texts */
u8* pcHeapBlockEnd(const void* p);    /* src/main/heap.c */
/* The line goes on the list of those read (system/readlines.h): the room's own
 * text, whichever the player chose to see (getDialogParamPointer). A gallery
 * scene, an online session and a minigame match (its prompt opens as line 0)
 * are not the player's game. */
static void noteLine(int dialog) {
    if (!readLinesOn() || portSceneReplayActive() || netplayActive() || pcMinigameMatch(NULL) >= 0) return;
    const uint8_t* table = rawFieldDialogBundle;
    const uint8_t* font = getFontData();
    const uint8_t* end = table ? pcHeapBlockEnd(table) : NULL;
    ptrdiff_t size = end ? end - table : 0;
    if (!font || size < 6 || size > INT32_MAX || dialog < 0) return;
    /* The table's number is its last entry's (getDialogParam0 finds the window
     * sizes after that one's offset): there is one more entry than it says. */
    uint32_t last = table[0] | table[1] << 8 | table[2] << 16 | (uint32_t)table[3] << 24;
    if (last > (uint32_t)(size - 6) / 2 || (uint32_t)dialog > last) return;
    int at = table[4 + 2 * dialog] | table[5 + 2 * dialog] << 8;
    if ((uint32_t)at < 6 + 2 * last || at >= size) return;
    readLinesNote(readLinesHash(table + at, (int)size - at, font[4] | font[5] << 8));
}
void pcObserveWindow(const void* window, int field, int actor, int dialog) {
    if (pcPhotoDrawing()) return;
    configure();
    if (xgSandboxCurrent()) return;
    noteLine(dialog);
    Window* w = find(window);
    if (!w) { for (int i = 0; i < 4; i++) if (!windows[i].window) { w = &windows[i]; break; } }
    if (w) *w = (Window){window, field, actor, dialog, -1, -1, -1, 0};
}
void pcObserveText(const void* window) {
    if (pcPhotoDrawing()) return;
    if (xgSandboxCurrent()) return;
    Window* w = find(window);
    if (!w) return;
    w->entry = 0; w->row = w->line = w->x = -1;
}
void pcObserveLine(const void* window, const void* image, int stride, int x, int width, int line, int odd) {
    if (pcPhotoDrawing()) return;
    configure();
    if (!historyOn || xgSandboxCurrent() || !image || stride <= 0 || stride > 128 || x < 0 || width <= 0 || x >= stride || width >= stride - x) return;
    Window* w = find(window);
    if (!w) return;
    if (!w->entry) {
        History* h = &history[historySerial % XG_HISTORY_CAPACITY];
        uint8_t* pixels = calloc(XG_HISTORY_WIDTH * 14 * XG_HISTORY_LINES, 1);
        if (!pixels) return;
        free(h->pixels);
        memset(h, 0, sizeof(*h));
        h->pixels = pixels;
        h->info = (XgHistory){++historySerial, w->field, w->actor, w->dialog, 0, 0, 0, fontPalettes[1], fontPalettes[2], h->pixels};
        w->entry = historySerial; w->row = w->x = w->line = -1;
        if (historyCount < XG_HISTORY_CAPACITY) historyCount++;
    }
    History* h = &history[(w->entry - 1) % XG_HISTORY_CAPACITY];
    if (h->info.sequence != w->entry) { w->entry = 0; return; }
    if (line != w->line || x <= w->x) w->row++;
    w->line = line; w->x = x;
    if (w->row >= XG_HISTORY_LINES) { h->info.truncated = 1; return; }
    h->info.lines = w->row + 1;
    const uint16_t* words = image;
    /* The sprite displays exactly cursorX * 4 pixels. The printer may
     * leave outline bits beyond that width; copying them exposes stale
     * pixels from the shared RAM line (especially after JP wide glyphs). */
    int end = (x + width) * 4;
    if (end > stride * 4) end = stride * 4;
    if (end > h->info.width) h->info.width = end;
    for (int y = 0; y < 13; y++) for (int p = 0; p < end; p++) {
        unsigned value = words[y * stride + p / 4] >> ((p & 3) * 4);
        h->pixels[(w->row * 14 + y) * XG_HISTORY_WIDTH + p] = (uint8_t)((value >> (odd ? 2 : 0)) & 3);
    }
}
