// The Attack viewer's lists on a deliberately interleaved catalog.
#include "battle_list.h"
#include "battle_shown.h"

#include <initializer_list>
#include <string>

static int checks, failures;
#include "test/check.h"

using namespace extras;

struct Move {
    std::string label;
    int category;
};

static const std::vector<Move> moves = {
    {"Spark", M_RAW},       {"Stand", M_POSE},      {"Rush", M_TURN},      {"Guided Kick", M_DEATHBLOW},
    {"Wild Jab", M_ATTACK}, {"光の一撃", M_ETHER},  {"Air Jab", M_ATTACK}, {"Flash", M_SPECIAL},
    {"Arc", M_INFINITY},    {"Wild Jab", M_ATTACK}, {"Bow", M_POSE},
};

static void checkMoves(int group, const char* filter, int order, std::initializer_list<BattleMoveRow> expected) {
    auto rows = battleMoveRows(moves, group, filter, order);
    EXPECTF(rows.size() == expected.size(), "group %d, '%s': expected %zu rows, got %zu", group, filter,
            expected.size(), rows.size());
    size_t i = 0;
    for (auto want : expected) {
        if (i >= rows.size())
            break;
        auto row = rows[i];
        EXPECTF(row.category == want.category && row.index == want.index,
                "group %d, '%s', row %zu: expected category %d, index %d, got %d, %d", group, filter, i,
                want.category, want.index, row.category, row.index);
        if (row.index >= 0)
            EXPECT(row.index < int(moves.size()) && moves[row.index].category == row.category);
        i++;
    }
}

static void moveRows() {
    checkMoves(BattleMoves, "", BattleGameOrder,
               {{M_ATTACK, -1}, {M_ATTACK, 4}, {M_ATTACK, 6}, {M_ATTACK, 9},
                {M_DEATHBLOW, -1}, {M_DEATHBLOW, 3}, {M_INFINITY, -1}, {M_INFINITY, 8},
                {M_ETHER, -1}, {M_ETHER, 5}, {M_SPECIAL, -1}, {M_SPECIAL, 7}, {M_TURN, -1}, {M_TURN, 2}});
    checkMoves(BattlePoses, "  ", BattleGameOrder, {{M_POSE, -1}, {M_POSE, 1}, {M_POSE, 10}});
    checkMoves(BattleAllAnimations, "", BattleByName,
               {{M_ATTACK, -1}, {M_ATTACK, 6}, {M_ATTACK, 4}, {M_ATTACK, 9},
                {M_DEATHBLOW, -1}, {M_DEATHBLOW, 3}, {M_INFINITY, -1}, {M_INFINITY, 8},
                {M_ETHER, -1}, {M_ETHER, 5}, {M_SPECIAL, -1}, {M_SPECIAL, 7}, {M_TURN, -1}, {M_TURN, 2},
                {M_POSE, -1}, {M_POSE, 10}, {M_POSE, 1}, {M_RAW, -1}, {M_RAW, 0}});

    checkMoves(BattleMoves, "GUID ki", BattleGameOrder, {{M_DEATHBLOW, -1}, {M_DEATHBLOW, 3}});
    checkMoves(BattleMoves, "  KIC\t guided  ", BattleByName, {{M_DEATHBLOW, -1}, {M_DEATHBLOW, 3}});
    checkMoves(BattleMoves, "一撃", BattleByName, {{M_ETHER, -1}, {M_ETHER, 5}});
    EXPECT(moves[5].label == "光の一撃");
    checkMoves(BattleMoves, "rush", BattleGameOrder, {{M_TURN, -1}, {M_TURN, 2}});
    checkMoves(BattleAllAnimations, "s", BattleGameOrder,
               {{M_SPECIAL, -1}, {M_SPECIAL, 7}, {M_TURN, -1}, {M_TURN, 2},
                {M_POSE, -1}, {M_POSE, 1}, {M_RAW, -1}, {M_RAW, 0}});
    checkMoves(BattleMoves, "guid jab", BattleGameOrder, {});
    checkMoves(BattlePoses, "kick", BattleByName, {});
    checkMoves(BattleAllAnimations, "missing", BattleByName, {});
    EXPECT(battleMoveRows(std::vector<Move>{}, BattleAllAnimations, "", BattleGameOrder).empty());
}

static void enemyRows() {
    struct Enemy {
        int set, entity;
        std::string label;
    };
    const std::vector<Enemy> enemies = {
        {7, 3, "Red Wing"}, {9, 2, "blue Wing"}, {1, 0, "Red Wing"}, {3, 1, "set 003 / 1"}, {2, 0, "白い鳥"},
    };
    EXPECT(battleEnemyRows(enemies, "", BattleGameOrder) == std::vector<int>({0, 1, 2, 3, 4}));
    EXPECT(battleEnemyRows(enemies, "", BattleByName) == std::vector<int>({1, 0, 2, 3, 4}));
    auto rows = battleEnemyRows(enemies, "wi RED", BattleByName);
    EXPECT(rows == std::vector<int>({0, 2}));
    if (rows.size() == 2) {
        EXPECT(enemies[rows[0]].set == 7 && enemies[rows[0]].entity == 3);
        EXPECT(enemies[rows[1]].set == 1 && enemies[rows[1]].entity == 0);
    }
    EXPECT(battleEnemyRows(enemies, "003", BattleGameOrder) == std::vector<int>({3}));
    EXPECT(battleEnemyRows(enemies, "白い鳥", BattleByName) == std::vector<int>({4}));
    EXPECT(battleEnemyRows(enemies, "blue red", BattleGameOrder).empty());
    const std::vector<Enemy> accented = {{5, 1, "Éclair"}};
    EXPECT(battleEnemyRows(accented, "ÉCL", BattleGameOrder) == std::vector<int>({0}));
    EXPECT(battleEnemyRows(accented, "écl", BattleGameOrder).empty());
    EXPECT(battleEnemyRows(std::vector<Enemy>{}, "", BattleByName).empty());

    const std::vector<Enemy> numbered = {
        {9, 0, "白い鳥10"}, {2, 1, "白い鳥01"}, {5, 3, "白い鳥2"}, {7, 2, "白い鳥1"},
    };
    EXPECT(battleEnemyRows(numbered, "", BattleByName) == std::vector<int>({1, 3, 2, 0}));
    EXPECT(battleEnemyRows(numbered, "", BattleGameOrder) == std::vector<int>({0, 1, 2, 3}));
    EXPECT(numbered[1].label == "白い鳥01" && numbered[3].label == "白い鳥1");
}

static void numberedMoves() {
    const std::vector<Move> numbered = {
        {"Turn 10", M_TURN}, {"turn 1", M_TURN}, {"Turn 01", M_TURN}, {"Turn 2", M_TURN},
        {"Turn 1000000000000000000000001", M_TURN}, {"Turn 999999999999999999999999", M_TURN},
        {"Turn 1000000000000000000000000", M_TURN},
    };
    auto indices = [&](int order) {
        std::vector<int> result;
        for (auto row : battleMoveRows(numbered, BattleMoves, "", order))
            result.push_back(row.index);
        return result;
    };
    EXPECT(indices(BattleByName) == std::vector<int>({-1, 1, 2, 3, 0, 5, 6, 4}));
    EXPECT(indices(BattleGameOrder) == std::vector<int>({-1, 0, 1, 2, 3, 4, 5, 6}));
    using battle_list::byName;
    EXPECT(byName("set 003 / 2", "SET 3 / 10"));
    EXPECT(!byName("A00", "a0") && !byName("a0", "A00"));
    EXPECT(byName("A0", "A0a") && byName("A0a", "A1"));
    EXPECT(byName("É2", "é1") && byName("z10", "É2"));
}

static void failedChoice() {
    const BattleSetup shown{4, 10, 20, 2, 0, "白い鳥01"};
    BattleSetup choice{1, 3, 12, 0, 1, "Enemy 012 / 1"};
    battleLoadFailed(false, {}, choice);
    EXPECT(battleSetupValue(choice) == "1 3 12 0 1");
    EXPECT(choice.enemyLabel == "Enemy 012 / 1");
    battleLoadFailed(true, shown, choice);
    EXPECT(battleSetupValue(choice) == "4 10 20 2 0");
    EXPECT(choice.enemyLabel == "白い鳥01");
}

int main() {
    moveRows();
    enemyRows();
    numberedMoves();
    failedChoice();
    EXPECT(battleFirstLoad(false, false, false));
    EXPECT(!battleFirstLoad(false, true, false)); // the first draw tried and failed
    EXPECT(!battleFirstLoad(false, false, true)); // a verb asked and failed
    EXPECT(!battleFirstLoad(true, false, false));
    if (failures) {
        fprintf(stderr, "battle lists: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("battle lists: %d checks passed\n", checks);
    return 0;
}
