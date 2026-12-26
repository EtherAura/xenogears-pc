/* The battle preview's shown scene (battle_shown.h): PNG and GIF names,
 * and a refused load that leaves the scene before it described. */
#include "battle_shown.h"

#include <cstdio>
#include <string>

static int checks, failures;
#include "test/check.h"

using extras::BattleSetup;

/* character, arena, enemySet, gear, enemy */
static const BattleSetup A = {0, 3, 12, 0, 1};
static const BattleSetup B = {4, 10, 20, 2, 0};

static const struct {
    BattleSetup setup;
    int slot, target;
    bool full;
    int kind, id, program, frame;
    const char* name;
} pictures[] = {
    {A, 0, 3, false, 2, 110, 1, 57, "actor0_form0_arena3_enemy12-1_slot0-3_move2-110-1_frame57.png"},
    /* One thing changed: arena, enemy set, enemy, form, slot and target, Full battle. */
    {{0, 4, 12, 0, 1}, 0, 3, false, 2, 110, 1, 57, "actor0_form0_arena4_enemy12-1_slot0-3_move2-110-1_frame57.png"},
    {{0, 3, 13, 0, 1}, 0, 3, false, 2, 110, 1, 57, "actor0_form0_arena3_enemy13-1_slot0-3_move2-110-1_frame57.png"},
    {{0, 3, 12, 0, 2}, 0, 3, false, 2, 110, 1, 57, "actor0_form0_arena3_enemy12-2_slot0-3_move2-110-1_frame57.png"},
    {{0, 3, 12, 1, 1}, 0, 3, false, 2, 110, 1, 57, "actor0_form1_arena3_enemy12-1_slot0-3_move2-110-1_frame57.png"},
    {A, 3, 0, false, 2, 110, 1, 57, "actor0_form0_arena3_enemy12-1_slot3-0_move2-110-1_frame57.png"},
    {A, 0, 3, true, 2, 110, 1, 57, "actor0_form0_arena3_enemy12-1_slot0-3_move2-110-1_frame57_full.png"},
    /* No move. */
    {A, 0, 3, false, -1, 0, 0, 0, "actor0_form0_arena3_enemy12-1_slot0-3_scene_frame0.png"},
};

/* One after the other, on the same shown setup. */
static const struct {
    BattleSetup chosen;
    bool works;
    const char* shown; /* after it */
} loads[] = {
    {A, true, "0 3 12 0 1"},
    {B, false, "0 3 12 0 1"},
    {B, true, "4 10 20 2 0"},
};

int main() {
    const int count = (int)(sizeof(pictures) / sizeof(pictures[0]));
    std::string names[sizeof(pictures) / sizeof(pictures[0])];
    for (int i = 0; i < count; i++) {
        const auto& p = pictures[i];
        names[i] = extras::battlePictureName(p.setup, p.slot, p.target, p.full, p.kind, p.id, p.program, p.frame);
        EXPECTF(names[i] == p.name, "picture %d: expected %s, came %s", i, p.name, names[i].c_str());
        for (int k = 0; k < i; k++) {
            EXPECTF(names[i] != names[k], "pictures %d and %d: expected two names, came %s for both", k, i,
                    names[i].c_str());
        }
    }

    auto animation = [](int frame, int scale) {
        return extras::battlePictureName(A, 0, 3, true, 2, 110, 1, frame, scale);
    };
    EXPECT(animation(0, 1) == "actor0_form0_arena3_enemy12-1_slot0-3_move2-110-1_full_320x224.gif");
    EXPECT(animation(57, 1) == animation(0, 1));
    EXPECT(animation(57, 2) == "actor0_form0_arena3_enemy12-1_slot0-3_move2-110-1_full_640x448.gif");

    BattleSetup shown = {};
    for (int i = 0; i < (int)(sizeof(loads) / sizeof(loads[0])); i++) {
        const auto& l = loads[i];
        const std::string chosen = extras::battleSetupValue(l.chosen);
        std::string created;
        int calls = 0;
        const bool loaded = extras::battleLoad(l.chosen, shown, [&](const BattleSetup& s) {
            calls++;
            created = extras::battleSetupValue(s);
            return l.works;
        });
        const std::string value = extras::battleSetupValue(shown);
        EXPECTF(loaded == l.works && value == l.shown, "load %d of %s: expected %s, shown %s; came %s, shown %s", i,
                chosen.c_str(), l.works ? "true" : "false", l.shown, loaded ? "true" : "false", value.c_str());
        EXPECTF(calls == 1 && created == chosen, "load %d: expected 1 call of create with %s; came %d, the last with %s",
                i, chosen.c_str(), calls, created.c_str());
    }
    if (failures) {
        fprintf(stderr, "battle shown: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("battle shown: %d checks passed\n", checks);
    return 0;
}
