#ifndef PORT_UI_ARENA_SAVE_LABEL_H
#define PORT_UI_ARENA_SAVE_LABEL_H

#include "l10n.h"

// The row of a party picker: its list holds the ready-made heroes and the saves.
inline const char* arenaPartyLabel(int player, bool com) {
    if (player == 0) return N_("Party");
    if (player == 2) return com ? N_("Side 2's party (COM)") : N_("Player 2's party");
    return com ? N_("Side 1's party (COM)") : N_("Player 1's party");
}

#endif
