#ifndef PORT_SYSTEM_GAMETEXT_LIVE_H
#define PORT_SYSTEM_GAMETEXT_LIVE_H

#include "gametext.h"
#include "gametext_second.h"

/* One entry per item, up to the next wait. The original cursor determines
 * WHEN to show a letter. Its place on the screen never depends on how many
 * letters have been shown. Width and nativeEnd are in four-pixel units. */
typedef struct {
    int16_t nativeRow, nativeEnd;
    int16_t row, x, end; /* pixels including the outline, x < 0 for a blank */
    int16_t hyphen; /* width including the outline, zero if absent */
} GtLivePlace;

enum { GT_LIVE_MAX = 4096, GT_LIVE_DASH = 7 };
int gtLiveNeed(const SecondLine* text, int width, const GtLayout* layout);
int gtLiveBattlePair(GtImage* image, int member, int line);
int gtLiveWordBreak(const SecondItem* items, int count, int i);
int gtLivePlan(const SecondItem* items, int count, int unspaced, int width, int available,
               const GtLayout* layout, GtLivePlace* places);
int gtLiveSwapPlan(const SecondItem* items, int count, int unspaced, int width, int available,
                   const GtLayout* layout, GtLivePlace* places);
void gtLiveSwap(const void* window, int table, int line, const char* source, const char* printed);

/* Source of a queued line and the printer's original settings. */
int gtLiveSource(const uint8_t* start, char source[80], GtLayout* layout);
int gtLiveWindowLine(const void* window, const uint8_t* start, int* table);
extern unsigned gtLiveGeneration;

#endif
