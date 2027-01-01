#pragma once

#ifdef PLATFORM_PC

#include <stdio.h>
#include <string.h>

#include "l10n.h"
extern "C" {
#include "card/card.h"
}
#include "card/saves.h"

namespace menu {

// The directory lists every game. Only cardGameSaves lists complete saves
// of this one. The first block identifies a row even without a "No.".
struct CardLoad {
    CardGameSave save{};
    const char* why = nullptr;

    bool enabled() const { return save.block != 0 && !why; }

    template <typename CanLoad>
    static CardLoad choice(int slot, const CardSave* row, const CardGameSave* saves, int count, int region,
                           bool running, bool busy, CanLoad canLoad) {
        if (busy) return {}; // the card's own warning
        if (!running) return {{}, N_("Start the game first.")};
        if (!row) return {{}, N_("Choose a save")};
        for (int i = 0; i < count; ++i) {
            const CardGameSave& s = saves[i];
            if (s.card != slot || s.block != row->block || row->blocks != 1) continue;
            if (s.region != region) return {{}, N_("This save is of the other region's game.")};
            const char* reason = nullptr;
            if (!canLoad(&s, &reason)) return {{}, reason ? reason : N_("Could not load this save")};
            return {s};
        }
        return {{}, N_("This is not a complete save of this game.")};
    }

    template <typename Translate>
    void details(char* disc, size_t discSize, char* time, size_t timeSize, Translate tr) const {
        const unsigned seconds = save.playTime / 60;
        snprintf(disc, discSize, tr("Disc %d"), save.disc);
        snprintf(time, timeSize, tr("Play time %u:%02u:%02u"), seconds / 3600, seconds / 60 % 60, seconds % 60);
    }
};

// The image lives in memory. A replacement can keep the file name, the
// block, the title and even the play time of the save the player saw.
struct CardLoadSelection {
    CardLoad load;
    int slot = -1;
    CardSave row{};
    char path[sizeof(Card::path)]{};
    uint8_t bytes[CARD_BLOCK]{};

    void remember(int selected, const Card& card, const CardSave& picked) {
        if (picked.block < 1 || picked.block >= CARD_BLOCKS) {
            slot = -1;
            return;
        }
        slot = selected;
        row = picked;
        memcpy(path, card.path, sizeof path);
        memcpy(bytes, card.data + row.block * CARD_BLOCK, sizeof bytes);
    }

    bool matches(int selected, const Card& card, const CardSave* picked) const {
        return picked && selected == slot && card.present && strcmp(path, card.path) == 0 &&
               picked->block == row.block && picked->blocks == row.blocks && strcmp(picked->name, row.name) == 0 &&
               memcmp(bytes, card.data + row.block * CARD_BLOCK, sizeof bytes) == 0;
    }
};

// The same row can become loadable when a disc is configured or a session
// ends. A gap between frames means the player left this page and came back.
struct CardLoadContext {
    int frame;
    unsigned settings;
    bool online, search;

    bool follows(const CardLoadContext& last) const {
        return frame == last.frame + 1 && settings == last.settings && online == last.online && search == last.search;
    }
};

} // namespace menu

#endif // PLATFORM_PC
