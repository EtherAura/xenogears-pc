/* The arena's match rules for custom teams (arena_rules.h): the menu draws
 * them (port/src/ui/arena.cpp), these decide. */
#include <string.h>

#include "arena.h"
#include "arena_rules.h"
#include "pad.h"

/* ---- the loadout's review (arena_roster.h) ---- */

void pcArenaLoadoutChanged(ArenaLoadoutReview* review) { review->ready = 0; }

int pcArenaLoadoutReady(const ArenaLoadoutReview* review) {
    if (review->ready != 3) return 0;
    return memcmp(&review->current, &review->approved[0], sizeof(review->current)) == 0 &&
           memcmp(&review->current, &review->approved[1], sizeof(review->current)) == 0;
}

int pcArenaLoadoutApprove(ArenaLoadoutReview* review, int player, int approve) {
    if (player < 0 || player > 1) return 0;
    unsigned mask = 1u << player;
    if (approve) {
        memcpy(&review->approved[player], &review->current, sizeof(review->current));
        review->ready |= mask;
    } else {
        review->ready &= ~mask;
    }
    return pcArenaLoadoutReady(review);
}

/* ---- the disc's records ---- */

int pcArenaCatalogTakes(const XgBeast* record, int gear) {
    if (record->hp <= 0) return 0;
    return gear ? record->visual == -1 && record->gear : record->visual == 1;
}

const XgBeast* pcArenaCatalogFind(const XgBeast* list, int count, ArenaEnemy id) {
    for (int i = 0; i < count; i++) {
        if (list[i].set == id.bank && list[i].type == id.type) return &list[i];
    }
    return NULL;
}

int pcArenaLoadoutPlayable(const ArenaLoadout* loadout, const ArenaCatalog* catalog) {
    int playable = 0;
    for (int i = 0; i < pcArenaStageCount(); i++) playable |= pcArenaStageId(i) == loadout->stage;
    int gears = loadout->callGear || loadout->startInGear;
    for (int side = 0; side < 2; side++) {
        const ArenaEnemyTeam* team = &loadout->side[side];
        for (int i = 0; i < team->count; i++) {
            if (pcArenaCatalogFind(catalog->enemies, catalog->enemyCount, team->enemy[i]) == NULL) {
                playable = 0;
            } else if (gears && (team->gearSlots & (1 << i)) &&
                       pcArenaCatalogFind(catalog->gears, catalog->gearCount, team->gear[i]) == NULL) {
                playable = 0;
            }
        }
    }
    return playable;
}

/* ---- the teams ---- */

int pcArenaSideCap(int side, int members) { return (side == 0 ? 3 : 5) - members; }

int pcArenaTeamAdd(ArenaEnemyTeam* team, ArenaEnemy enemy, int copies, int cap) {
    if (copies < 1 || team->count + copies > cap || team->count + copies > ARENA_ROSTER_SLOTS) return 0;
    for (int i = 0; i < copies; i++) {
        for (int stat = 0; stat < ARENA_ROSTER_STATS; stat++) team->multiplier[team->count][stat] = 100;
        team->enemy[team->count++] = enemy;
    }
    return 1;
}

void pcArenaTeamRemove(ArenaEnemyTeam* team, int slot) {
    if (slot < 0 || slot >= team->count) return;
    for (int j = slot + 1; j < team->count; j++) {
        team->enemy[j - 1] = team->enemy[j];
        team->gear[j - 1] = team->gear[j];
        memcpy(team->multiplier[j - 1], team->multiplier[j], sizeof team->multiplier[j]);
    }
    unsigned lower = (1u << slot) - 1; /* the Gears before it stay, those after move down a bit */
    team->gearSlots = (team->gearSlots & lower) | ((team->gearSlots >> 1) & ~lower);
    team->count--;
    if (team->count == 0) memset(team->items, 0, ARENA_ROSTER_ITEMS);
}

int pcArenaTeamsReady(const ArenaLoadout* loadout, int both, int online, const int members[2]) {
    const ArenaEnemyTeam* first = &loadout->side[0];
    const ArenaEnemyTeam* second = &loadout->side[1];
    for (int side = 0; side < 2; side++) {
        if (loadout->side[side].count > pcArenaSideCap(side, members[side])) return 0;
    }
    if (loadout->mixed) {
        return online || (first->count + second->count != 0 && (members[0] != 0 || first->count != 0) &&
                          (members[1] != 0 || second->count != 0));
    }
    return second->count != 0 && (!both || first->count != 0);
}

/* ---- confirming on one machine ---- */

void pcArenaConfirmBegin(ArenaConfirmPads* pads) { pads->held[0] = pads->held[1] = 1; }

void pcArenaConfirmPoll(ArenaLoadoutReview* review, ArenaConfirmPads* pads, int canApprove) {
    for (int player = 0; player < 2; player++) {
        SDL_JoystickID device = padProfileDevice(player);
        if (device != pads->device[player]) {
            pcArenaLoadoutApprove(review, player, 0);
            pads->device[player] = device;
            pads->held[player] = 1;
        }
        int pressed = device != 0 && padGamepadHeld(device, ARENA_CONFIRM_BUTTON);
        if (pressed && !pads->held[player] && canApprove) {
            pcArenaLoadoutApprove(review, player, !(review->ready & (1 << player)));
        }
        pads->held[player] = (unsigned char)pressed;
        /* A COM's side (xg-9rjj) has no player to confirm: it is ready with the loadout as it stands. */
        if (pcVersusComSetting(player) && canApprove && !(review->ready & (1 << player))) {
            pcArenaLoadoutApprove(review, player, 1);
        }
    }
}

/* ---- the online lobby ---- */

int pcArenaLobbyPoll(ArenaLobby* lobby) {
    memset(lobby, 0, sizeof *lobby); /* no lobby: nothing in it */
    lobby->state =netplayRosterLobbyState(&lobby->agreed, lobby->proposal, lobby->detail, sizeof lobby->detail);
    if (lobby->state != NETPLAY_ROSTER_READY) return 0;
    /* Both players confirmed the same loadout and both lobbies ended READY together
     * (netplay_launch.c reviewFinalRoster): each peer launches the start it agreed. */
    netplayRosterLobbyStop();
    return 1;
}
