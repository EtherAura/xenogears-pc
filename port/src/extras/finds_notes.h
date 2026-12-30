#ifndef PORT_EXTRAS_FINDS_NOTES_H
#define PORT_EXTRAS_FINDS_NOTES_H

#include <array>

namespace extras::treasure {
// Exceptions require evidence from a room's script. Never infer that two
// gifts exclude one another just because the same person offers both.
struct Omission {
    int room;          // -1 for a mark in any room
    int variable, bit; // variable -1 for the whole room
    const char* reason;
    int soldItem = -1; // keep a replacement find on a modified disc
};
struct Alternative {
    int variable, bit;
    int group;
    const char* reason;
};
inline constexpr std::array<Omission, 1> omissions{{
    {196, 293, 1, "US and JP actor 54 checks and takes 5G before giving Dog Food.", 0x59},
}};
inline constexpr std::array<Alternative, 0> alternatives{};
} // namespace extras::treasure
#endif
