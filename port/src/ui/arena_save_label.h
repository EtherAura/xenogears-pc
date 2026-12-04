#ifndef PORT_UI_ARENA_SAVE_LABEL_H
#define PORT_UI_ARENA_SAVE_LABEL_H

#include "l10n.h"

inline const char* arenaSaveLabel(int player, bool com) {
    if (player == 0) return N_("Memory card save");
    if (player == 2) return com ? N_("Side 2's save (COM)") : N_("Player 2's save");
    return com ? N_("Side 1's save (COM)") : N_("Player 1's save");
}

#endif
