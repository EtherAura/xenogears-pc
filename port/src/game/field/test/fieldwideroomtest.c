/* The room still on screen through a field change, with wide.c's real hooks. */
#include "field/field.h"
#include "pc_game.h"
#include "system/wide_room_note.h"
#include "test/check.h"
#include "../wide_room.h"

static int checks;
s32 fieldMapNumber;
FieldBss_800B2184 op9DVar1;

/* The menu still consults the opt-out list by the game's current number. */
static int optOutRoom;
const char* pcWideOptOut(int kind, int id) {
    optOutRoom = id;
    return NULL;
}
void pcWideBlock(unsigned int reason, int on) {}
void pcFirstPersonEnd(void) {}
void fieldSpeedMovie(int on) {}
void pcTransitionRoom(int on) {}

int main(void) {
    static const int rooms[] = {405, 4, 83, 490};

    CHECK(fieldWideRoom(FIELD_WIDE_NO_ROOM, 0xF000 | 405) == 405);
    CHECK(fieldWideRoom(0xA000 | 490, 4) == 490);
    CHECK(fieldWideRoom(0, 83) == 0);
    fieldMapNumber = 0x1000 | 83;
    CHECK(pcFieldWideRoom() == 83);

    op9DVar1.m18_backgroundClearColor[0] = 1;
    for (unsigned i = 0; i < sizeof rooms / sizeof rooms[0]; i++) {
        int room = rooms[i];
        fieldMapNumber = 0x2000 | room;
        pcFieldWideScene();
        CHECK(wideRoomGet() == room);
        fieldMapNumber = 0x4000 | (room + 1);
        CHECK(pcFieldWideRoom() == room);
        CHECK(pcFieldWideKeepsClear() == (room != 405));
        pcFieldWideMenu(1);
        pcFieldWideMenu(0);
        CHECK(optOutRoom == room + 1);
        CHECK(pcFieldWideRoom() == room);
        pcFieldWideScene();
        CHECK(pcFieldWideRoom() == room + 1);
        CHECK(pcFieldWideKeepsClear());
    }

    /* A restored game has no note, even after closing its menu. */
    fieldMapNumber = 0x8000 | 405;
    wideRoomClear(); /* loadedHooks */
    CHECK(pcFieldWideRoom() == 405);
    pcFieldWideMenu(0);
    fieldMapNumber = 4;
    CHECK(pcFieldWideRoom() == 4);
    pcFieldWideScene();
    fieldMapNumber = 83;
    CHECK(pcFieldWideRoom() == 4);
    pcFieldWideExit();
    CHECK(wideRoomGet() == FIELD_WIDE_NO_ROOM);
    CHECK(pcFieldWideRoom() == 83);

    printf("fieldwideroomtest: %d checks passed\n", checks);
    return 0;
}
