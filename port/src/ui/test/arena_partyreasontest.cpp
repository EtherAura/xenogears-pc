#include "ui/arena_saves.h"
#include "ui/l10n.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

const char* l10nText(const char* english) {
    return english;
}

static void expect(bool condition, const char* step) {
    if (!condition) {
        std::fprintf(stderr, "ui_arena_partyreasontest: %s\n", step);
        std::exit(1);
    }
}

using Formatter = decltype(menu::arenaPartyReason);

static void expectReason(const char* context, Formatter* format, int reason, int member, const char* expected) {
    char line[512] = {};
    format(reason, member, line, sizeof line);
    if (std::strcmp(line, expected) != 0) {
        std::fprintf(stderr, "ui_arena_partyreasontest: %s, reason %d, member %d\nexpected: %s\nactual:   %s\n",
                     context, reason, member, expected, line);
        std::exit(1);
    }
}

int main() {
    using menu::arenaPartyPanelReason;
    using menu::arenaPartyReason;
    using menu::arenaPartyReasonMember;

    const int picked[XG_PARTY_MEMBERS] = {7, 9, 255};
    const int member = arenaPartyReasonMember(picked, 1);
    expect(member == 9, "slot 1 resolves to character 9");
    expect(arenaPartyReasonMember(picked, 0) == 7, "slot 0 resolves to character 7");
    const int emptyMember = arenaPartyReasonMember(picked, 2);
    expect(emptyMember == 255, "slot 2 keeps the empty-pick sentinel");
    expect(arenaPartyReasonMember(picked, -1) == -1, "negative slot has no member");
    expect(arenaPartyReasonMember(picked, XG_PARTY_MEMBERS) == -1, "past-the-end slot has no member");

    const char* const messages[] = {
        "This save is not complete any more: read the memory cards again.", // XG_PARTY_BAD_SAVE
        "The disc's text could not be read, and the members' names come from it.", // XG_PARTY_NO_CODES
        "Citan (sword) has not joined in this save.", // XG_PARTY_NOT_JOINED
        "This party could not be made from the save.", // XG_PARTY_BAD_HEADER
        "This save is of the other region's game.", // XG_PARTY_BAD_REGION
        "Choose one to three different members.", // XG_PARTY_BAD_MEMBERS
        "Citan (sword)'s record is not one the game makes (its command loadout).", // XG_PARTY_BAD_LOADOUT
        "Citan (sword)'s Gear number is outside the game's range.", // XG_PARTY_BAD_GEAR
        "Billy's loaded rounds are outside the game's range.", // XG_PARTY_BAD_LOADED_AMMO
        "Citan (sword)'s HP is outside the game's range (at most its maximum, a maximum of 1 to 999).", // XG_PARTY_BAD_HP
        "Citan (sword)'s EP is outside the game's range (at most its maximum, a maximum of up to 99).", // XG_PARTY_BAD_EP
        "Citan (sword)'s level is outside the game's range (1 to 99).", // XG_PARTY_BAD_LEVEL
        "Citan (sword)'s AP per turn is outside the game's range (1 to 7).", // XG_PARTY_BAD_AP
        "Citan (sword)'s name has characters the game's names cannot have.", // XG_PARTY_BAD_NAME
        "The save's items are outside the game's ranges (1 to 99 of each).", // XG_PARTY_BAD_ITEMS
        "The save's ammunition is outside the game's ranges (1 to 99 of each).", // XG_PARTY_BAD_AMMO
        "The rounds left in the save's ammunition are outside the game's range (0 to 100).", // XG_PARTY_BAD_AMMO_TABLE
        "Citan (sword)'s experience to the next level is outside the game's range (1 or more).", // XG_PARTY_BAD_EXP
    };
    static_assert(sizeof messages / sizeof messages[0] == XG_PARTY_REASONS - 1);
    for (int reason = XG_PARTY_OK + 1; reason < XG_PARTY_REASONS; ++reason) {
        const char* expected = messages[reason - 1];
        expectReason("party refusal", arenaPartyReason, reason, member, expected);
        expectReason("save panel", arenaPartyPanelReason, reason, member, expected);
    }

    // The inventory text must also be identical without a character.
    expectReason("party refusal", arenaPartyReason, XG_PARTY_BAD_ITEMS, -1, messages[XG_PARTY_BAD_ITEMS - 1]);
    expectReason("save panel", arenaPartyPanelReason, XG_PARTY_BAD_ITEMS, -1, messages[XG_PARTY_BAD_ITEMS - 1]);

    const int invalidMembers[] = {-1, 11, emptyMember};
    for (int invalidMember : invalidMembers) {
        expectReason("party refusal", arenaPartyReason, XG_PARTY_NOT_JOINED, invalidMember,
                     "A member has not joined in this save.");
        expectReason("save panel", arenaPartyPanelReason, XG_PARTY_NOT_JOINED, invalidMember,
                     " has not joined in this save.");
    }

    expectReason("party refusal", arenaPartyReason, XG_PARTY_OK, member, "That party could not be used (reason 0).");
    expectReason("party refusal", arenaPartyReason, -1, member, "That party could not be used (reason -1).");
    expectReason("party refusal", arenaPartyReason, XG_PARTY_REASONS, member, "That party could not be used (reason 19).");
    expectReason("party refusal", arenaPartyReason, XG_PARTY_REASONS + 1, member, "That party could not be used (reason 20).");

    std::puts("ui_arena_partyreasontest: ok");
    return 0;
}
