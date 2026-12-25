#ifndef WIDE_ROOM_NOTE_H
#define WIDE_ROOM_NOTE_H

/* The field on screen, from unpack until the next unpack, field exit or
 * state load. Only the game thread reads or changes this note. */
enum { FIELD_WIDE_NO_ROOM = -1 };

void wideRoomSet(int room);
void wideRoomClear(void);
int wideRoomGet(void);

#endif /* WIDE_ROOM_NOTE_H */
