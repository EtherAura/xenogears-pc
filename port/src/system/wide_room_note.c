#include "wide_room_note.h"

/* Keep the note in the platform layer. A game module's data and BSS are
 * saved, restored and reset whole, including any control variables a
 * compiler puts there to emulate thread-local storage. */
static int loadedRoom = FIELD_WIDE_NO_ROOM;

void wideRoomSet(int room) {
    loadedRoom = room;
}

void wideRoomClear(void) {
    loadedRoom = FIELD_WIDE_NO_ROOM;
}

int wideRoomGet(void) {
    return loadedRoom;
}
