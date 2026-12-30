// No window, disc or real memory card. The reader of room scripts has its
// own tests. Exercise the marks, card snapshots and the page's view of them.
#include "extras/save_choice.h"
#include "extras/treasure_count.h"
#include "ui/arena_saves.h"
#include "ui/l10n.h"

#include <cstring>

extern "C" {
#include "card/card.h"
}

using namespace extras;
using namespace extras::treasure;
static int checks;
#include "test/check.h"

GameState gameState;
static int loaded = 1, match, gauntlet, replay, mode = 1;
static int listed = 2, cardReads;
static bool removed;
static uint8_t blocks[2][CARD_BLOCK];

extern "C" {
int g_playTimeInVsync;
char* gameRecordPath(const char*, unsigned) { return nullptr; }
int pcArenaGameLoaded() { return loaded; }
int pcArenaMatchOn() { return match; }
int pcGauntletLaunchActive() { return gauntlet; }
int portSceneReplayActive() { return replay; }
int portGameMode() { return mode; }
void cardImagesInit() { ++cardReads; }
int cardGameRegion() {
#if VERSION_JP
    return 'J';
#else
    return 'U';
#endif
}
int cardGameSaves(CardGameSave* out, int max, int region) {
    if (max < 2 || region != cardGameRegion()) return 0;
    for (int i = 0; i < listed; ++i) {
        out[i] = {};
        out[i].region = region;
        out[i].card = i;
        out[i].block = 1;
        out[i].number = 5;
    }
    return listed;
}
const uint8_t* cardGameSaveBlock(const CardGameSave* save) {
    if (save->card >= listed || (removed && save->card == 1)) return nullptr;
    return blocks[save->card];
}
const char* l10nText(const char* key) { return key; }
}
std::string menu::saveLabel(const CardGameSave& save, bool) { return std::to_string(save.card); }

const char* area(int room) { return room < 50 ? "Village" : room < 500 ? "Tower" : nullptr; }
const char* room(int n) { return n == 418 || n == 419 ? "Moving platforms" : "Hall"; }

int main() {
    std::vector<XgFind> records = {
        {XG_FIND_CHEST, 419, -1, 3, 511, 15, 1, {0x104}},
        {XG_FIND_GIFT, 1, -1, 2, 4, 0, 3, {1, 2, 2}},
        {XG_FIND_CHEST, 418, 421, 8, 11, 3, 1, {0x24}},
        {XG_FIND_GIFT, 2, -1, 4, 4, 1, 1, {4}},
        {XG_FIND_GIFT, 2, -1, 5, 4, 2, 1, {5}},
        {XG_FIND_CHEST, 1, -1, 6, 4, 3, 1, {6}},
        {XG_FIND_CHEST, 501, -1, 5, 4, 4, 1, {7}},
        {XG_FIND_GIFT, 2, -1, 7, 4, 5, 1, {8}},
    };
    const std::array<Omission, 1> omit{{{-1, 4, 5, "shop"}}};
    const std::array<Alternative, 2> groups{{{4, 1, 1, "red"}, {4, 2, 1, "blue"}}};
    auto list = [&](const uint16_t* vars) { return count(records, vars, area, room, omit, groups); };

    CHECK(xgFindItemCategory(1) == 2 && xgFindItemCategory(0x105) == 0 && xgFindItemCategory(0x270) == 1);
    CHECK(xgFindItemCategory(0x321) == 3 && xgFindItemCategory(0x448) == 4 && xgFindItemCategory(0xffff) == -1);
    CHECK((Count{200, 201}.percent() == 99 && Count{2, 3}.percent() == 66 && Count{}.percent() == 0));
    XgFind sale{XG_FIND_GIFT, 196, -1, 54, 293, 1, 1, {0x59}};
    CHECK(count({sale}, nullptr, area, room).places.empty());
    sale.items[0] = 0x58;
    CHECK(count({sale}, nullptr, area, room).totals.gifts.total == 1);
    gameState.m231A_fieldID = 0xC1A2;
    CHECK(xgSaveVarsRoom() == 418);
    mode = 3;
    CHECK(xgSaveVarsRoom() == -1 && xgSaveVarsGame());
    auto* live = gameState.m1930_fieldVarsBackup;
    live[0] = 12;
    live[4] = 1;
    live[511] = 0x8000;
    for (int i = 0; i < 512; ++i) {
        blocks[1][CARD_SAVE_AT(0x1930 + 2 * i)] = live[i] & 255;
        blocks[1][CARD_SAVE_AT(0x1930 + 2 * i + 1)] = live[i] >> 8;
    }
    SaveChoice choice;
    choice.read(true, false);
    CHECK(choice.sources.size() == 1 && choice.current()->live && cardReads == 0);
    match = 1;
    choice.read(true, false);
    CHECK(!choice.current() && cardReads == 0);
    match = 0;
    choice.read(true);
    CHECK(choice.sources.size() == 3 && choice.current()->live && choice.current()->vars[0] == 12);
    auto snapshot = list(choice.current()->vars);
    CHECK(snapshot.places.size() == 3 && snapshot.places[0].name == "Village" && snapshot.places[1].name == "Tower");
    uint8_t visited[730] = {};
    CHECK(snapshot.places[2].name.empty());
    CHECK(snapshot.reached(visited, area) == (std::vector<int>{0, 1}));
    auto& tower = snapshot.places[1];
    CHECK(tower.rooms.size() == 1 && tower.rooms[0].finds.size() == 2);
    CHECK(tower.counts.chests.total == 2 && tower.counts.chests.taken == 1 && tower.counts.together().percent() == 50);
    CHECK(snapshot.totals.gifts.total == 2 && snapshot.totals.chests.total == 4);
    auto& village = snapshot.places[0];
    CHECK(village.counts.gifts.taken == 1 && village.counts.together().percent() == 33);
    auto& finds = village.rooms[0].finds;
    CHECK(finds.size() == 4 && finds.front().record.itemCount == 3);
    CHECK(finds[0].visible() && !finds[1].visible() && !finds[2].visible());
    // The setting only changes names. A room, gift or card cannot keep
    // a separate reveal flag after the player turns the setting off.
    CHECK(finds[0].visible(false) && finds[0].visible(true));
    CHECK(!finds[1].visible(false) && finds[1].visible(true));
    CHECK(!finds[1].visible() && !finds[1].found);
    CHECK(tower.rooms[0].finds.front().visible(true) && !tower.rooms[0].finds.front().visible());
    CHECK(village.counts.together().taken == 1 && snapshot.reached(visited, area).size() == 2);
    auto unknown = list(nullptr);
    const auto& first = unknown.places.front().rooms.front().finds.front();
    CHECK(!first.visible() && first.visible(true) && !first.found);
    choice.selected = 2;
    choice.read(true);
    CHECK(choice.selected == 2 && !choice.current()->live && choice.current()->save.card == 1);
    CHECK(!memcmp(choice.current()->vars, live, sizeof gameState.m1930_fieldVarsBackup));
    auto saved = list(choice.current()->vars);
    CHECK(saved.totals.together().taken == snapshot.totals.together().taken);
    CHECK(!saved.places[0].rooms[0].finds[1].visible());
    for (int bits : {2, 4, 6}) {
        live[4] = 1 | bits | 16;
        auto other = list(live);
        CHECK(other.totals.gifts.taken == 2 && other.totals.gifts.total == 2);
        CHECK(other.reached(visited, area).size() == 3 && other.places[2].counts.together().percent() == 100);
    }
    removed = true;
    uint16_t vars[512];
    CHECK(!xgSaveVars(&choice.current()->save, vars));
    choice.read(true);
    CHECK(choice.sources.size() == 2 && choice.current()->live);
    choice.read(false);
    CHECK(choice.sources.size() == 1 && !choice.current()->live);
    auto empty = list(choice.current()->vars);
    CHECK(empty.reached(visited, area).empty());
    // Nothing taken and the room visited has no pickup of its own.
    visited[20] = 1;
    CHECK(empty.reached(visited, area) == std::vector<int>{0});
    CHECK(empty.places[0].rooms.front().finds.size() == 4);
    CHECK(empty.places[1].rooms.front().finds.front().visible(true));
    CHECK(empty.reached(visited, area).size() == 1); // revealing names cannot reveal places
    visited[419] = 1;
    CHECK(empty.reached(visited, area) == (std::vector<int>{0, 1}));
    CHECK(empty.totals.together().taken == 0 && empty.totals.together().total == 6);
    listed = 0;
    for (auto* flag : {&match, &gauntlet, &replay}) {
        *flag = 1;
        choice.read(true);
        CHECK(!choice.current() && !xgSaveVars(nullptr, vars));
        *flag = 0;
    }
    loaded = 0;
    choice.read(true);
    CHECK(!choice.current());
    printf("treasure: %d checks passed\n", checks);
    return 0;
}
