#include "ui/arena_members.h"

#include <cstdio>
#include <cstdlib>

using namespace arena_members;

static void expect(bool condition, const char* step) {
    if (!condition) {
        std::fprintf(stderr, "ui_arena_memberpicktest: %s\n", step);
        std::exit(1);
    }
}

int main() {
    CardGameSave save{};
    save.joined = (1 << 7) | (1 << 2) | (1 << 5) | (1 << 0);
    save.party[0] = 7;
    save.party[1] = 7;
    save.party[2] = 2;
    int picked[3] = {0, 5, 2};

    pickSaveParty(picked, save);
    expect(pickedCount(picked) == 2 && picked[0] == 7 && picked[1] == 2 && picked[2] == 255,
           "default order survives a duplicate slot");

    save.party[1] = 255;
    pickSaveParty(picked, save);
    expect(pickedCount(picked) == 2 && picked[0] == 7 && picked[1] == 2 && picked[2] == 255,
           "default order survives an empty slot");

    save.party[1] = 4;
    pickSaveParty(picked, save);
    expect(pickedCount(picked) == 2 && picked[0] == 7 && picked[1] == 2 && picked[2] == 255,
           "default order survives an unjoined member");

    expect(!checkboxEnabled(memberJoined(save, 4), pickedSlot(picked, 4) >= 0, pickedCount(picked)),
           "an unjoined member is disabled with room in the party");
    expect(checkboxEnabled(memberJoined(save, 5), pickedSlot(picked, 5) >= 0, pickedCount(picked)),
           "a joined member can be selected with room in the party");
    appendPick(picked, 5);
    expect(pickedCount(picked) == 3 && picked[0] == 7 && picked[1] == 2 && picked[2] == 5,
           "the new pick appends at the end");

    expect(!checkboxEnabled(memberJoined(save, 0), pickedSlot(picked, 0) >= 0, pickedCount(picked)),
           "a fourth pick is disabled");
    int leader = pickedSlot(picked, 7);
    expect(leader == 0 && checkboxEnabled(memberJoined(save, 7), leader >= 0, pickedCount(picked)),
           "the selected leader is enabled at capacity");
    removePick(picked, leader);
    expect(pickedCount(picked) == 2 && picked[0] == 2 && picked[1] == 5 && picked[2] == 255,
           "removing the leader promotes the next pick and compacts the slots");

    removePick(picked, 1);
    expect(pickedCount(picked) == 1 && picked[0] == 2 && picked[1] == 255 && picked[2] == 255,
           "removing the second pick leaves the leader in place");
    removePick(picked, 0);
    expect(pickedCount(picked) == 0 && picked[0] == 255 && picked[1] == 255 && picked[2] == 255,
           "removing the last pick clears all three slots");

    std::puts("ui_arena_memberpicktest: ok");
    return 0;
}
