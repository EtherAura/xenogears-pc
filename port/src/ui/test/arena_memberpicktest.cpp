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

    // Ready-made heroes: anybody, but one form of a character at a time.
    for (int id = 0; id < CARD_SAVE_MEMBERS; ++id) {
        const int other = otherForm(id);
        expect(other < 0 ? id != 2 && id != 6 && id != 9 && id != 10 : otherForm(other) == id && other != id,
               "Citan and Emeralda have two forms, each the other's");
        expect(heroEnabled(picked, id), "everybody can go into an empty party");
    }
    expect(otherForm(2) == 9 && otherForm(6) == 10, "the forms are paired by character");
    XgHeroLoadout heroes{};
    int (&party)[3] = heroes.party.members;
    for (int& id : party) id = 255;
    appendPick(party, 9);
    expect(!heroEnabled(party, 2) && heroEnabled(party, 9) && heroEnabled(party, 6) && heroEnabled(party, 10),
           "the second form shuts out the first alone");
    appendPick(party, 6);
    expect(!heroEnabled(party, 10) && heroEnabled(party, 6) && heroEnabled(party, 0), "and the first form the second");
    appendPick(party, 0);
    expect(!heroEnabled(party, 1) && !heroEnabled(party, 2) && heroEnabled(party, 0) && heroEnabled(party, 6) &&
               heroEnabled(party, 9),
           "a full party can only lose somebody");
    for (int k = 0; k < 3; ++k) {
        heroes.levels[k] = 10 + k;
        heroes.hand[k].place[XG_HERO_CLOTHES] = 100 + k;
    }
    removeHero(heroes, 0);
    expect(party[0] == 6 && party[1] == 0 && party[2] == 255 && heroes.levels[0] == 11 && heroes.levels[1] == 12 &&
               heroes.levels[2] == 0,
           "a level of their own moves with its hero, and the place left over has the party's again");
    expect(heroes.hand[0].place[XG_HERO_CLOTHES] == 101 && heroes.hand[1].place[XG_HERO_CLOTHES] == 102 &&
               heroes.hand[2].place[XG_HERO_CLOTHES] == XG_HERO_FITTING,
           "so does what was chosen by hand");
    expect(heroEnabled(party, 2) && !heroEnabled(party, 10), "with Citan gone either of the forms can come back");
    removeHero(heroes, 1);
    expect(party[0] == 6 && party[1] == 255 && heroes.levels[0] == 11 && heroes.levels[1] == 0 &&
               heroes.hand[0].place[XG_HERO_CLOTHES] == 101 && heroes.hand[1].place[XG_HERO_CLOTHES] == XG_HERO_FITTING,
           "removing the last hero takes its own choices along");

    std::puts("ui_arena_memberpicktest: ok");
    return 0;
}
