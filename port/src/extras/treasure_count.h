#ifndef PORT_EXTRAS_TREASURE_COUNT_H
#define PORT_EXTRAS_TREASURE_COUNT_H

#include <algorithm>
#include <string>
#include <vector>
#include "finds.h"
#include "finds_notes.h"

namespace extras::treasure {
struct Count {
    int taken = 0, total = 0;
    void add(bool found) {
        taken += found;
        ++total;
    }
    // Reserve 100% for an actually complete area, even on a modified disc.
    int percent() const { return total ? (int)(100LL * taken / total) : 0; }
};

struct Counts {
    Count chests, gifts;
    Count together() const { return {chests.taken + gifts.taken, chests.total + gifts.total}; }
    void add(int kind, bool found) { (kind == XG_FIND_GIFT ? gifts : chests).add(found); }
};

struct Find {
    XgFind record;
    bool found;
    bool visible(bool showNames = false) const { return found || showNames; }
};
struct Room {
    std::string name;
    std::vector<Find> finds;
};
struct Place {
    std::string name;
    Counts counts;
    std::vector<Room> rooms;
    bool started() const { return counts.together().taken != 0; }
};
using Name = const char* (*)(int);
struct List {
    Counts totals;
    std::vector<Place> places;
    // A visit to any room opens the whole area, including rooms with no finds
    // yet. Collected items also establish a visit for older saves.
    std::vector<int> reached(const uint8_t (&visited)[730], Name area) const {
        std::vector<int> known;
        for (int i = 0; i < (int)places.size(); ++i) {
            const auto& p = places[i];
            if (p.started()) {
                known.push_back(i);
                continue;
            }
            for (int field = 0; field < 730; ++field) {
                if (!visited[field]) continue;
                const char* name = area(field);
                if (name && p.name == name) {
                    known.push_back(i);
                    break;
                }
            }
        }
        return known;
    }
};

// Use the names in the source language as keys. Two different descriptions
// might have the same translation. Story variants with the same name merge.
template <class Omit = decltype(omissions), class Groups = decltype(alternatives)>
List count(std::vector<XgFind> records, const uint16_t* vars, Name area, Name room,
           const Omit& omit = omissions, const Groups& groups = alternatives) {
    List list;
    std::stable_sort(records.begin(), records.end(), [](const XgFind& a, const XgFind& b) { return a.room < b.room; });
    std::vector<int> counted;
    for (const auto& f : records) {
        if ((unsigned)f.variable >= 512 || (unsigned)f.bit >= 16) continue;
        auto matches = [&](const auto& note) { return note.variable == f.variable && note.bit == f.bit; };
        if (std::any_of(omit.begin(), omit.end(), [&](const Omission& o) {
                return (o.room < 0 || o.room == f.room) && (o.variable < 0 || matches(o)) &&
                       (o.soldItem < 0 || (f.kind == XG_FIND_GIFT && f.itemCount == 1 && f.items[0] == o.soldItem));
            })) continue;

        // A shared chest has already been merged by xgFindsMerge. Its first
        // room owns it. A gift's entire list of items likewise has one mark.
        const bool found = vars && (vars[f.variable] & (1u << f.bit));
        bool taken = found;
        const auto choice = std::find_if(groups.begin(), groups.end(), matches);
        bool first = true;
        if (f.kind == XG_FIND_GIFT && choice != groups.end()) {
            first = std::find(counted.begin(), counted.end(), choice->group) == counted.end();
            if (first) counted.push_back(choice->group);
            for (const auto& other : groups) {
                if (other.group == choice->group && vars && (vars[other.variable] & (1u << other.bit))) taken = true;
            }
        }
        const char* label = area(f.room);
        if (!label) label = "";
        auto& places = list.places;
        auto p = std::find_if(places.begin(), places.end(), [&](const Place& x) { return x.name == label; });
        if (p == places.end()) {
            places.push_back({label, {}, {}});
            p = places.end() - 1;
        }
        if (first) {
            list.totals.add(f.kind, taken);
            p->counts.add(f.kind, taken);
        }
        const char* title = room(f.room);
        auto& rooms = p->rooms;
        auto r = std::find_if(rooms.begin(), rooms.end(), [&](const Room& x) { return x.name == title; });
        if (r == rooms.end()) {
            rooms.push_back({title, {}});
            r = rooms.end() - 1;
        }
        r->finds.push_back({f, found});
    }
    return list;
}
} // namespace extras::treasure
#endif
