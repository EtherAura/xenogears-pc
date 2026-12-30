#include "save_choice.h"
#include "ui/arena_saves.h"
#include "ui/l10n.h"

extern "C" {
#include "card/card.h"
}

namespace extras {
void SaveChoice::read(bool fromGame, bool cards) {
    const Source* last = current();
    std::vector<Source> next;
    selected = 0;
    if (fromGame && xgSaveVarsGame()) {
        Source game{true, {}, tr("This game"), {}};
        if (xgSaveVars(nullptr, game.vars)) next.push_back(game);
    }
    // The field shortcut reads only the running game. A card cannot stand
    // in for it when there is no field or the live snapshot is unavailable.
    if (!cards) {
        sources.swap(next);
        return;
    }
    cardImagesInit();
    CardGameSave list[2 * CARD_BLOCKS];
    const int n = cardGameSaves(list, 2 * CARD_BLOCKS, cardGameRegion());
    for (int i = 0; i < n; ++i) {
        const CardGameSave& s = list[i];
        Source source{false, s, menu::saveLabel(s, true), {}};
        if (!xgSaveVars(&s, source.vars)) continue;
        if (last && !last->live && last->save.card == s.card && last->save.block == s.block &&
            last->save.number == s.number)
            selected = (int)next.size();
        next.push_back(std::move(source));
    }
    sources.swap(next);
}
} // namespace extras
