#ifndef PORT_SYSTEM_GAMETEXT_SECOND_H
#define PORT_SYSTEM_GAMETEXT_SECOND_H

#include <stdint.h>

/* The values of the window's DialogWindow18 when it opened. */
typedef struct {
    int32_t m70_vars[4];
    int16_t m80_stringRef;
} SecondValues;

enum { SECOND_LETTER, SECOND_NEWLINE, SECOND_WAIT, SECOND_CLOSE };
typedef struct {
    uint16_t rows[11];
    uint8_t width;       /* 2 or 3 units of four pixels for a letter */
    uint8_t kind;
    uint32_t character;  /* Unicode, 0 if unknown */
} SecondItem;

typedef enum {
    SECOND_OK,
    SECOND_NO_SOURCE,
    SECOND_SCRIPTS_DIFFER,
    SECOND_NO_LINE,
    SECOND_BAD_CODE,
    SECOND_BAD_LETTER
} SecondReason;

typedef struct {
    const SecondItem* items;
    int count;
    SecondReason reason;
    int unspaced; /* Japanese or Chinese: no word hyphens, even among narrow signs */
} SecondLine;

/* One entry of the room's dialogue, from "disc", "other", "image" or "pack:<id>".
 * Returns 1 with items valid until the next call (nothing to free), or
 * 0 with the reason and no items. Values may be NULL for a text that
 * needs neither a number nor the window's string reference. */
#ifdef __cplusplus
extern "C"
#endif
int gameTextSecondLine(const char* source, int disc, int room, int line, const SecondValues* values, SecondLine* out);

/* The current battle's story or the world map's places (SECOND_BATTLE
 * or SECOND_PLACE). As above, but a blank counterpart is no line. */
int gameTextSecondTable(const char* source, int table, int line, const SecondValues* values, SecondLine* out);

#endif
