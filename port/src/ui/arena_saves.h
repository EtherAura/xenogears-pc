// The party pickers of the versus battles (xg-htn.35.143): a player's party
// from a memory-card save on this machine, no game loaded first (card/saves.h
// reads the cards, card/party.h packs and checks the party), or of ready-made
// heroes (card/heroes.h), which need no save.

#ifndef PORT_UI_ARENA_SAVES_H
#define PORT_UI_ARENA_SAVES_H

#include <stddef.h>
#include <string>

#include "card/heroes.h"
#include "card/party.h"
#include "card/saves.h"

namespace menu {

// Shared with the Extras pages that display a memory-card save's progress.
std::string saveLabel(const CardGameSave& save, bool showTime = false);

// Draws, where it is called (the Versus battle screen's party vs party
// block), player `player`'s picker (1 or 2: each its own choice, kept apart;
// both may pick the same save and the same members). Its list starts with the
// ready-made heroes: one to three of the eleven characters in the order they
// are ticked, a level for all and for each one alone, how well they are
// equipped and what they carry, kept in the settings
// (system/arena.h arena_heroes_*). This region's saves on both memory cards
// follow (each with its slot, number, place and play time), and for the save
// picked a member picker of the members who have joined in it (1-3, in order,
// the first leading; the save's own party at first). Going from the one to
// the other and back loses neither's choices. The cards are read each time
// the panel appears, and again on its button.
// Returns true while what is picked makes a party that passes the range
// checks, with *out that party record; false otherwise (*out is then left as
// it was). Player 0: this machine's own party for an online session (party vs
// party), a browser of its own.
// `com` marks a numbered side as COM-controlled in the row label.
// `otherParty`: the page draws the other player's panel too (player 1 or 2,
// both with true, in the same frame). Then heroes can take the average level
// of the other side's members (xgHeroAverageLevel): *out has it from the
// next frame at the latest. Player 0 with true is the host of a session in
// which both bring a party: the other one comes with the connection, *out has
// the level set by hand until then, and arenaHostHeroes gives what the heroes
// are made of. Elsewhere that choice counts as the level set by hand.
bool arenaSavesPanel(int player, XgPartyRecord* out, bool com = false, bool otherParty = false);

// Player 0's ready-made heroes where they wait for the level of the party that
// joins (as the panel was drawn last), else NULL: the session makes them again
// at that level (system/netplay.h heroesFollow).
const XgHeroLoadout* arenaHostHeroes();

// The gauntlet's picker with the ready-made heroes in its list, their choice
// kept as arena_heroes_gauntlet. `save`: the chosen save's block, valid until
// this picker refreshes. `heroes`: the chosen heroes' checked record, and
// `loadout` what it was made of (level, items, changes by hand), both valid
// until the next call. All NULL while nothing is chosen or the heroes make no
// party. In the latter case choosingHeroes still shows the chapter choice.
// bossLevels not NULL: the level row offers "Fits the boss" too and, with it
// chosen, shows this text (translated; "" for none) in the slider's place.
// Then loadout->levelFrom is XG_HERO_LEVEL_BOSS and the levels of `heroes`
// mean nothing: for each fight the caller takes a copy of *loadout, puts the
// level found into party.level, refits each member (xgHeroRefit at
// xgHeroShopLevel of xgHeroLevelOf) and makes the record again.
// Its rows are option rows: call it between opt::beginPage() and
// opt::endPage(), on a page that called opt::clearSubmenu() as it opened;
// elsewhere they draw nothing.
struct GauntletParty {
    bool choosingHeroes = false;
    const uint8_t* save = nullptr;
    const XgPartyRecord* heroes = nullptr;
    const XgHeroLoadout* loadout = nullptr;
};
GauntletParty gauntletPartyPicker(const char* bossLevels = nullptr);
const uint8_t* arenaItemSavePicker(int side);
const uint8_t* arenaHostItemSavePicker(bool show);

// Resolve XgPartyWhy::member to a picked character ID, or -1 for an invalid slot.
int arenaPartyReasonMember(const int (&picked)[XG_PARTY_MEMBERS], int slot);

// Format a known refusal for the save panel, using an empty name for invalid IDs.
void arenaPartyPanelReason(int reason, int characterId, char* out, size_t size);

// Format a refusal with the member's name where applicable, or "A member"
// for an invalid character ID. Unknown reasons include the numeric value.
void arenaPartyReason(int reason, int characterId, char* out, size_t size);

} // namespace menu

#endif
