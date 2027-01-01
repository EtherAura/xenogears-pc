// The Memory cards page's decision, using the real directory and checksum
// readers on in-memory cards. No game, drive, window or state files here.
#include "ui/card_load.h"
#include "card/savecheck.h"

#include <cstdlib>

using menu::CardLoad;
using menu::CardLoadContext;
using menu::CardLoadSelection;

int cardBusy(int) { return 0; }
int cardSaveGameTables(CardSaveTables* out) {
    *out = {};
    return 0;
}

static void expect(bool ok, const char* step) {
    if (ok) return;
    fprintf(stderr, "ui_card_loadtest: %s\n", step);
    exit(1);
}

static void seal(uint8_t* block) {
    uint8_t sum = 0;
    for (int i = CARD_SAVE_DATA; i < CARD_BLOCK - 1; ++i) sum += block[i];
    block[CARD_BLOCK - 1] = sum;
}

static uint8_t* add(int slot, const char* name, const char* title, int disc = 1) {
    auto* data = cards[slot].data;
    int b = cardCreateFile(data, name, 1, nullptr);
    expect(b > 0, "create a save");
    uint8_t* block = data + b * CARD_BLOCK;
    memset(block, 0, CARD_BLOCK);
    block[3] = 1;
    memcpy(block + 4, title, strlen(title));
    const unsigned time = (123 * 3600 + 2 * 60 + 5) * 60 + 59;
    for (unsigned i = 0; i < 4; ++i) block[CARD_SAVE_DATA + i] = time >> (8 * i);
    block[CARD_SAVE_AT(0x1930 + 2 * 82)] = disc - 1;
    seal(block);
    return block;
}

int main() {
    for (Card& card : cards) {
        cardFormatImage(card.data);
        card.present = 1;
    }
    // Two saves at the same block, on different cards. The JP title
    // carries a time instead of a number.
    add(0, "BASLUS-00664A", "XENOGEARS/No.01");
    add(0, "BISLPS-01160A", "First card");
    add(1, "BASLUS-00999A", "Other game");
    uint8_t* jp = add(1, "BISLPS-01160B", "123:02:05", 2);
    add(1, "BASLUS-00664B", "XENOGEARS/No.02");
    uint8_t* broken = add(1, "BISLPS-01160C", "Broken");
    ++broken[CARD_SAVE_DATA];

    CardSave rows[CARD_BLOCKS];
    CardGameSave saves[2 * CARD_BLOCKS];
    Card& card = cards[1];
    expect(cardListSaves(card.data, rows, CARD_BLOCKS) == 4, "all four directory entries are visible");
    const int count = cardGameSaves(saves, 2 * CARD_BLOCKS, 0);
    expect(count == 4, "only the four complete saves of this game");
    int probes = 0;
    const char* refusal = nullptr;
    auto canLoad = [&](const CardGameSave*, const char** why) {
        ++probes;
        *why = refusal;
        return !refusal;
    };
    auto choose = [&](const CardSave* row, int region = 'J', bool running = true, bool busy = false) {
        return CardLoad::choice(1, row, saves, count, region, running, busy, canLoad);
    };
    auto disabled = [](const CardLoad& choice, const char* reason) {
        expect(!choice.enabled() && choice.why && !strcmp(choice.why, reason), reason);
    };
    disabled(choose(nullptr), "Choose a save");
    disabled(choose(&rows[1], 'J', false), "Start the game first.");
    const CardLoad busy = choose(&rows[1], 'J', true, true);
    expect(!busy.enabled() && !busy.why, "a busy card shows the page's own warning");
    disabled(choose(&rows[0]), "This is not a complete save of this game.");
    disabled(choose(&rows[3]), "This is not a complete save of this game.");
    disabled(choose(&rows[1], 'U'), "This save is of the other region's game.");
    disabled(choose(&rows[2]), "This save is of the other region's game.");
    CardSave chain = rows[1];
    chain.blocks = -1;
    disabled(choose(&chain), "This is not a complete save of this game.");
    expect(probes == 0, "no disc check for an unusable row");

    const CardLoad choice = choose(&rows[1]);
    expect(choice.enabled() && choice.save.card == 1 && choice.save.block == 2 && choice.save.number == 0 &&
               !strcmp(choice.save.title, "123:02:05"), "the chosen JP save at its first block");
    auto english = [](const char* words) { return words; };
    char disc[32], time[64];
    choice.details(disc, sizeof disc, time, sizeof time, english);
    expect(!strcmp(disc, "Disc 2") && !strcmp(time, "Play time 123:02:05"), "time in vblanks rounded down");
    const CardLoad us = choose(&rows[2], 'U');
    expect(us.enabled() && us.save.number == 2 && us.save.disc == 1, "the US save on the same card");
    const char* reasons[] = {
        "Another start is already waiting.", "Not in an online session's window.",
        "Return to your game before starting another extra mode.", "Please wait for the current save, load or mode change.",
        "Not during the slowdown replay or with XG_OVERLAY_CD", "Needs the game on its own stack (not in this build)",
        "Not available on this platform yet", "This save is damaged.", "Disc 1 is not set up.", "Disc 2 is not set up."
    };
    for (const char* reason : reasons) {
        refusal = reason;
        disabled(choose(&rows[1]), reason);
    }

    CardLoadSelection asked;
    asked.load = choice;
    asked.remember(1, card, rows[1]);
    expect(asked.matches(1, card, &rows[1]), "unchanged selection");
    expect(!asked.matches(0, card, &rows[1]), "other slot");
    expect(!asked.matches(1, card, nullptr), "save gone");
    card.present = 0;
    expect(!asked.matches(1, card, &rows[1]), "card gone");
    card.present = 1;
    strcpy(card.path, "another.mcd");
    expect(!asked.matches(1, card, &rows[1]), "card replaced");
    card.path[0] = 0;
    CardSave moved = rows[1];
    ++moved.block;
    expect(!asked.matches(1, card, &moved), "same name, another first block");
    moved = rows[1];
    ++moved.name[12];
    expect(!asked.matches(1, card, &moved), "different name in the same block");
    ++jp[CARD_SAVE_PARTY];
    seal(jp);
    expect(cardGameSaveBlock(&asked.load.save) == jp && !asked.matches(1, card, &rows[1]),
           "a different valid save under the same name, title and time");
    const CardLoadContext previous{12, 4, true, false};
    expect(CardLoadContext{13, 4, true, false}.follows(previous), "keep the answer across page frames");
    expect(!CardLoadContext{15, 4, true, false}.follows(previous), "check again on returning to the page");
    expect(!CardLoadContext{13, 5, true, false}.follows(previous), "disc settings changed");
    expect(!CardLoadContext{13, 4, false, false}.follows(previous), "online session ended");
    expect(!CardLoadContext{13, 4, true, true}.follows(previous), "the same row now shown in Search");
    return 0;
}
