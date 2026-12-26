#ifndef PORT_EXTRAS_BATTLE_LIST_H
#define PORT_EXTRAS_BATTLE_LIST_H

#include <algorithm>
#include <string_view>
#include <vector>

namespace extras {

enum { M_ATTACK, M_DEATHBLOW, M_INFINITY, M_ETHER, M_SPECIAL, M_TURN, M_POSE, M_RAW, M_COUNT };
enum { BattleMoves, BattlePoses, BattleAllAnimations };
enum { BattleGameOrder, BattleByName };

namespace battle_list {

// Only ASCII has case here. UTF-8 names keep their original bytes.
inline unsigned char fold(unsigned char c) {
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

inline bool digit(char c) {
    return c >= '0' && c <= '9';
}

// Consume a run, keeping just the significant digits. Even very long numbers
// can be compared by length and then by their digits, without conversion.
inline std::string_view takeNumber(std::string_view& name) {
    while (!name.empty() && name.front() == '0')
        name.remove_prefix(1);
    size_t n = 0;
    while (n < name.size() && digit(name[n]))
        n++;
    auto number = name.substr(0, n);
    name.remove_prefix(n);
    return number;
}

inline bool byName(std::string_view a, std::string_view b) {
    while (!a.empty() && !b.empty()) {
        if (digit(a.front()) && digit(b.front())) {
            auto x = takeNumber(a);
            auto y = takeNumber(b);
            if (x.size() != y.size())
                return x.size() < y.size();
            if (x != y)
                return x < y;
        } else {
            auto x = fold(a.front()), y = fold(b.front());
            if (x != y)
                return x < y;
            a.remove_prefix(1);
            b.remove_prefix(1);
        }
    }
    return a.empty() && !b.empty();
}

inline bool matches(std::string_view label, std::string_view filter) {
    constexpr std::string_view spaces = " \t\r\n\v\f";
    auto same = [](char a, char b) { return fold(a) == fold(b); };
    auto start = filter.find_first_not_of(spaces);
    while (start != std::string_view::npos) {
        auto end = filter.find_first_of(spaces, start);
        auto word = filter.substr(start, end - start);
        if (std::search(label.begin(), label.end(), word.begin(), word.end(), same) == label.end())
            return false;
        start = filter.find_first_not_of(spaces, end);
    }
    return true;
}

} // namespace battle_list

struct BattleMoveRow {
    int category;
    int index; // -1 for the heading, otherwise the index play() takes
};

// Read only label and category. The catalog itself stays in playback order.
template <class Move>
std::vector<BattleMoveRow> battleMoveRows(const std::vector<Move>& moves, int group, std::string_view filter, int order) {
    std::vector<int> sections[M_COUNT];
    for (int i = 0; i < int(moves.size()); i++) {
        int category = moves[i].category;
        if ((group == BattleMoves && category >= M_POSE) || (group == BattlePoses && category != M_POSE))
            continue;
        if (battle_list::matches(moves[i].label, filter))
            sections[category].push_back(i);
    }
    std::vector<BattleMoveRow> rows;
    for (int category = 0; category < M_COUNT; category++) {
        auto& section = sections[category];
        if (section.empty())
            continue;
        if (order == BattleByName)
            std::stable_sort(section.begin(), section.end(), [&](int a, int b) {
                return battle_list::byName(moves[a].label, moves[b].label);
            });
        rows.push_back({category, -1});
        for (int i : section)
            rows.push_back({category, i});
    }
    return rows;
}

// Index the disc's list so even identical labels keep their own set and entity.
template <class Enemy>
std::vector<int> battleEnemyRows(const std::vector<Enemy>& enemies, std::string_view filter, int order) {
    std::vector<int> rows;
    for (int i = 0; i < int(enemies.size()); i++)
        if (battle_list::matches(enemies[i].label, filter))
            rows.push_back(i);
    if (order == BattleByName)
        std::stable_sort(rows.begin(), rows.end(), [&](int a, int b) {
            return battle_list::byName(enemies[a].label, enemies[b].label);
        });
    return rows;
}

inline bool battleFirstLoad(bool loaded, bool tried, bool asked) {
    return !loaded && !tried && !asked;
}

} // namespace extras

#endif
