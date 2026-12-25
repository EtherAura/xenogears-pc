#ifndef PORT_GAME_FIELD_WIDE_ROOM_H
#define PORT_GAME_FIELD_WIDE_ROOM_H

#include "../../system/wide_room_note.h"

/* The script can request the destination while the old room is still drawn.
 * Before the first unpack or after a state load, go by the current number. */
static inline int fieldWideRoom(int loaded, int current) {
    return (loaded == FIELD_WIDE_NO_ROOM ? current : loaded) & 0xFFF;
}

int pcFieldWideRoom(void);

#endif /* PORT_GAME_FIELD_WIDE_ROOM_H */
