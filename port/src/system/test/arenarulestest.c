/* The arena's match rules for custom teams (port/src/system/arena_rules.c):
 * the disc's catalog and whether it can field a loadout, each side's cap,
 * adding and removing enemies, the teams a review needs, the players'
 * confirmation on one machine, and the online lobby's outcome. The stage
 * list, the controllers, the COM sides and the lobby are this file's. */
#include <stdio.h>
#include <string.h>

#include "system/arena_rules.h"
#include "system/pad.h"

static int checks;
#include "test/check.h"

/* ---- what arena_rules.c calls ---- */

static const int stages[] = {1, 3, 7};
int pcArenaStageCount(void) { return (int)(sizeof stages / sizeof stages[0]); }
int pcArenaStageId(int i) { return i >= 0 && i < pcArenaStageCount() ? stages[i] : -1; }

static SDL_JoystickID device[2];
static int select_[2], com[2];
SDL_JoystickID padProfileDevice(int port) { return device[port]; }
int padGamepadHeld(SDL_JoystickID which, int button) {
    for (int p = 0; p < 2; p++) {
        if (device[p] == which && which != 0) return button == ARENA_CONFIRM_BUTTON && select_[p];
    }
    return 0;
}
int pcVersusComSetting(int side) { return com[side]; }

static int lobbyState, lobbyStops;
static NetplayStart lobbyStart;
static const char* lobbyProposal = "";
int netplayRosterLobbyState(NetplayStart* start, char* proposal, char* detail, size_t detailSize) {
    if (lobbyState == NETPLAY_ROSTER_IDLE) return lobbyState;
    *start = lobbyStart;
    snprintf(proposal, ARENA_LOADOUT_CODE, "%s", lobbyProposal);
    snprintf(detail, detailSize, "%s", lobbyState == NETPLAY_ROSTER_FAILED ? "no answer" : "");
    return lobbyState;
}
void netplayRosterLobbyStop(void) {
    lobbyStops++;
    lobbyState = NETPLAY_ROSTER_IDLE;
}

/* ---- the catalog ---- */

static XgBeast record(int set, int type, int visual, int gear, int hp) {
    XgBeast b;
    memset(&b, 0, sizeof b);
    b.set = set, b.type = type, b.visual = visual, b.gear = gear, b.hp = hp;
    return b;
}

static ArenaEnemy id(int bank, int type) { return (ArenaEnemy){(unsigned char)bank, (unsigned char)type}; }

static int catalog(void) {
    XgBeast sprite = record(1, 0, 1, 0, 120), model = record(40, 2, -1, 1, 3000);
    XgBeast noGear = record(41, 0, -1, 0, 3000), down = record(2, 1, 1, 0, 0);
    CHECK(pcArenaCatalogTakes(&sprite, 0) && !pcArenaCatalogTakes(&sprite, 1));
    CHECK(pcArenaCatalogTakes(&model, 1) && !pcArenaCatalogTakes(&model, 0));
    CHECK(!pcArenaCatalogTakes(&noGear, 0) && !pcArenaCatalogTakes(&noGear, 1)); /* a 3D enemy, not a Gear */
    CHECK(!pcArenaCatalogTakes(&down, 0) && !pcArenaCatalogTakes(&down, 1));     /* no HP: not offered */

    XgBeast enemies[] = {record(1, 0, 1, 0, 120), record(1, 3, 1, 0, 80), record(9, 1, 1, 0, 400)};
    XgBeast gears[] = {record(40, 2, -1, 1, 3000)};
    ArenaCatalog c = {enemies, 3, gears, 1};
    CHECK(pcArenaCatalogFind(enemies, 3, id(1, 3)) == &enemies[1]);
    CHECK(pcArenaCatalogFind(enemies, 3, id(1, 1)) == NULL);
    CHECK(pcArenaCatalogFind(enemies, 0, id(1, 0)) == NULL);

    /* A character party against two enemies on a listed stage. */
    ArenaLoadout l;
    memset(&l, 0, sizeof l);
    l.stage = 3;
    l.side[1].count = 2;
    l.side[1].enemy[0] = id(1, 0);
    l.side[1].enemy[1] = id(9, 1);
    CHECK(pcArenaLoadoutPlayable(&l, &c));
    l.stage = 2; /* not one of the list's */
    CHECK(!pcArenaLoadoutPlayable(&l, &c));
    l.stage = 7;
    l.side[1].enemy[1] = id(9, 2); /* not on this disc */
    CHECK(!pcArenaLoadoutPlayable(&l, &c));
    l.side[1].enemy[1] = id(9, 1);
    l.side[0].count = 1; /* player 1's enemies count too */
    l.side[0].enemy[0] = id(5, 5);
    CHECK(!pcArenaLoadoutPlayable(&l, &c));
    l.side[0].enemy[0] = id(1, 3);
    CHECK(pcArenaLoadoutPlayable(&l, &c));

    /* An assigned Gear counts only with Gears in use. */
    l.side[1].gearSlots = 2;
    l.side[1].gear[1] = id(40, 9); /* no such Gear */
    CHECK(pcArenaLoadoutPlayable(&l, &c));
    l.callGear = 1;
    CHECK(!pcArenaLoadoutPlayable(&l, &c));
    l.callGear = 0, l.startInGear = 1;
    CHECK(!pcArenaLoadoutPlayable(&l, &c));
    l.side[1].gear[1] = id(40, 2);
    CHECK(pcArenaLoadoutPlayable(&l, &c));
    l.side[1].gearSlots = 1; /* slot 0 assigned, its Gear unknown */
    l.side[1].gear[0] = id(40, 9);
    CHECK(!pcArenaLoadoutPlayable(&l, &c));
    l.side[1].gearSlots = 0;
    CHECK(pcArenaLoadoutPlayable(&l, &c));
    return 0;
}

/* ---- the teams ---- */

static int teams(void) {
    CHECK(pcArenaSideCap(0, 0) == 3 && pcArenaSideCap(1, 0) == 5);
    CHECK(pcArenaSideCap(0, 3) == 0 && pcArenaSideCap(1, 3) == 2 && pcArenaSideCap(0, 1) == 2);

    ArenaEnemyTeam t;
    memset(&t, 0, sizeof t);
    t.items[4] = 9;
    CHECK(pcArenaTeamAdd(&t, id(1, 0), 2, 5));
    CHECK(t.count == 2 && t.enemy[1].bank == 1 && t.enemy[1].type == 0);
    for (int i = 0; i < 2; i++) {
        for (int s = 0; s < ARENA_ROSTER_STATS; s++) CHECK(t.multiplier[i][s] == 100);
    }
    CHECK(!pcArenaTeamAdd(&t, id(2, 0), 4, 5) && t.count == 2); /* past the cap: nothing added */
    CHECK(!pcArenaTeamAdd(&t, id(2, 0), 0, 5) && t.count == 2);
    CHECK(pcArenaTeamAdd(&t, id(2, 0), 1, 5) && pcArenaTeamAdd(&t, id(3, 1), 1, 5) && t.count == 4);

    /* Slots 0, 2 and 3 have Gears; slot 2's stats changed. Taking slot 1 out moves 2 and 3 up. */
    t.gearSlots = 1 | 4 | 8;
    t.gear[0] = id(40, 0), t.gear[2] = id(40, 2), t.gear[3] = id(40, 3);
    t.multiplier[2][0] = 250;
    pcArenaTeamRemove(&t, 1);
    CHECK(t.count == 3 && t.enemy[1].bank == 2 && t.enemy[2].bank == 3);
    CHECK(t.gearSlots == (1 | 2 | 4));
    CHECK(t.gear[1].type == 2 && t.gear[2].type == 3 && t.gear[0].type == 0);
    CHECK(t.multiplier[1][0] == 250 && t.multiplier[2][0] == 100);
    pcArenaTeamRemove(&t, 0);
    CHECK(t.count == 2 && t.gearSlots == (1 | 2) && t.enemy[0].bank == 2 && t.multiplier[0][0] == 250);
    pcArenaTeamRemove(&t, 5); /* no such slot */
    CHECK(t.count == 2 && t.items[4] == 9);
    pcArenaTeamRemove(&t, 1);
    pcArenaTeamRemove(&t, 0);
    CHECK(t.count == 0 && t.gearSlots == 0 && t.items[4] == 0); /* an empty team has no items */

    /* A cap above the roster's eight slots: the slots bound the team on their own. */
    memset(&t, 0, sizeof t);
    CHECK(!pcArenaTeamAdd(&t, id(1, 0), 9, 9) && t.count == 0);
    CHECK(pcArenaTeamAdd(&t, id(1, 0), 6, 9) && t.count == 6);
    CHECK(pcArenaTeamAdd(&t, id(2, 1), 2, 9) && t.count == ARENA_ROSTER_SLOTS);
    for (int i = 6; i < 8; i++) {
        CHECK(t.enemy[i].bank == 2 && t.enemy[i].type == 1);
        for (int s = 0; s < ARENA_ROSTER_STATS; s++) CHECK(t.multiplier[i][s] == 100);
    }
    CHECK(!pcArenaTeamAdd(&t, id(3, 0), 1, 9) && t.count == ARENA_ROSTER_SLOTS);

    /* What a draft needs before its review. */
    const int none[2] = {0, 0};
    ArenaLoadout l;
    memset(&l, 0, sizeof l);
    CHECK(!pcArenaTeamsReady(&l, 0, 0, none)); /* player 2 has no enemies */
    l.side[1].count = 1;
    CHECK(pcArenaTeamsReady(&l, 0, 0, none));
    CHECK(pcArenaTeamsReady(&l, 0, 1, none));
    CHECK(!pcArenaTeamsReady(&l, 1, 0, none)); /* both sides enemy teams: player 1's is empty */
    l.side[0].count = 3;
    CHECK(pcArenaTeamsReady(&l, 1, 0, none));
    l.side[0].count = 4; /* past player 1's three slots */
    CHECK(!pcArenaTeamsReady(&l, 1, 0, none));
    l.side[0].count = 0;
    l.side[1].count = 6;
    CHECK(!pcArenaTeamsReady(&l, 0, 0, none));

    /* Mixed teams on one machine: someone on each side, an enemy in all, each side within its slots. */
    l.mixed = 1;
    l.side[1].count = 0;
    const int saves[2] = {3, 2}, first[2] = {3, 0}, second[2] = {0, 2};
    CHECK(!pcArenaTeamsReady(&l, 0, 0, saves)); /* two saved parties and no enemy: party vs party's */
    l.side[1].count = 1;
    CHECK(pcArenaTeamsReady(&l, 0, 0, saves));
    l.side[1].count = 4; /* player 2's five slots: two characters and three enemies */
    CHECK(!pcArenaTeamsReady(&l, 0, 0, saves));
    l.side[1].count = 3;
    CHECK(pcArenaTeamsReady(&l, 0, 0, saves));
    l.side[0].count = 1; /* player 1's three characters fill its side */
    CHECK(!pcArenaTeamsReady(&l, 0, 0, saves));
    l.side[0].count = 0, l.side[1].count = 0;
    CHECK(!pcArenaTeamsReady(&l, 0, 0, first)); /* player 2: no save and no enemy */
    l.side[1].count = 2;
    CHECK(pcArenaTeamsReady(&l, 0, 0, first));
    l.side[1].count = 0;
    l.side[0].count = 1;
    CHECK(pcArenaTeamsReady(&l, 0, 0, second)); /* player 1: enemies only */
    /* Online each player builds their own side: as it stands, within its slots. */
    l.side[0].count = 0;
    CHECK(pcArenaTeamsReady(&l, 0, 1, first));
    l.side[0].count = 1;
    CHECK(!pcArenaTeamsReady(&l, 0, 1, first));
    return 0;
}

/* ---- confirming on one machine ---- */

static void poll(ArenaLoadoutReview* r, ArenaConfirmPads* pads, int canApprove) {
    pcArenaConfirmPoll(r, pads, canApprove);
}

static int confirm(void) {
    ArenaLoadoutReview r;
    ArenaConfirmPads pads;
    memset(&r, 0, sizeof r);
    memset(&pads, 0, sizeof pads);
    r.current.loadout.stage = 1;
    r.current.loadout.side[1].count = 1;

    /* Select held when the review opens is no confirmation; its next press is. */
    device[0] = 7, device[1] = 8;
    select_[0] = 1;
    pcArenaConfirmBegin(&pads);
    poll(&r, &pads, 1);
    CHECK(r.ready == 0 && pads.device[0] == 7 && pads.device[1] == 8);
    select_[0] = 0;
    poll(&r, &pads, 1);
    CHECK(r.ready == 0);
    select_[0] = 1;
    poll(&r, &pads, 1);
    CHECK(r.ready == 1);
    poll(&r, &pads, 1); /* held: no repeat */
    CHECK(r.ready == 1);
    select_[1] = 1;
    poll(&r, &pads, 1);
    CHECK(r.ready == 3 && pcArenaLoadoutReady(&r));

    /* A change takes both back; the review's approvals are of the choice as it was. */
    r.current.loadout.side[1].count = 2;
    CHECK(!pcArenaLoadoutReady(&r));
    /* Both bits set is not enough: each approval must be of the loadout as it stands. Player 1
     * approving the change leaves player 2's of the earlier one, and the other way round. */
    CHECK(pcArenaLoadoutApprove(&r, 0, 1) == 0 && r.ready == 3 && !pcArenaLoadoutReady(&r));
    CHECK(pcArenaLoadoutApprove(&r, 1, 1) == 1 && r.ready == 3 && pcArenaLoadoutReady(&r));
    r.current.loadout.side[1].count = 3;
    CHECK(pcArenaLoadoutApprove(&r, 1, 1) == 0 && r.ready == 3 && !pcArenaLoadoutReady(&r));
    CHECK(pcArenaLoadoutApprove(&r, 0, 1) == 1 && r.ready == 3 && pcArenaLoadoutReady(&r));
    r.current.loadout.side[1].count = 2;
    CHECK(!pcArenaLoadoutReady(&r));
    pcArenaLoadoutChanged(&r);
    CHECK(r.ready == 0);

    /* A press toggles; nothing while the loadout cannot be confirmed. */
    select_[0] = select_[1] = 0;
    poll(&r, &pads, 1);
    select_[0] = 1;
    poll(&r, &pads, 0);
    CHECK(r.ready == 0);
    select_[0] = 0;
    poll(&r, &pads, 1);
    select_[0] = 1;
    poll(&r, &pads, 1);
    CHECK(r.ready == 1);
    select_[0] = 0;
    poll(&r, &pads, 1);
    select_[0] = 1;
    poll(&r, &pads, 1);
    CHECK(r.ready == 0); /* taken back */
    poll(&r, &pads, 1);
    select_[0] = 0;
    poll(&r, &pads, 1);
    select_[0] = 1;
    poll(&r, &pads, 1);
    CHECK(r.ready == 1);

    /* Another controller for player 1 (one swapped, or unplugged): its confirmation goes, and a
     * Select already down on the new one waits to be let go. */
    device[0] = 9;
    poll(&r, &pads, 1);
    CHECK(r.ready == 0 && pads.device[0] == 9);
    select_[0] = 0;
    poll(&r, &pads, 1);
    select_[0] = 1;
    poll(&r, &pads, 1);
    CHECK(r.ready == 1);
    device[0] = 0; /* none: the menu's Confirm as Player 1 then */
    poll(&r, &pads, 1);
    CHECK(r.ready == 0 && pads.device[0] == 0);
    CHECK(pcArenaLoadoutApprove(&r, 0, 1) == 0 && r.ready == 1);

    /* A COM's side is ready as the loadout stands, once it can be confirmed. */
    select_[1] = 0;
    com[1] = 1;
    poll(&r, &pads, 0);
    CHECK(r.ready == 1);
    poll(&r, &pads, 1);
    CHECK(r.ready == 3 && pcArenaLoadoutReady(&r));
    com[1] = 0;
    CHECK(!pcArenaLoadoutApprove(&r, 2, 1) && pcArenaLoadoutApprove(&r, 1, 0) == 0 && r.ready == 1);
    return 0;
}

/* ---- the online lobby ---- */

static int lobby(void) {
    ArenaLobby l;
    memset(&l, 0x55, sizeof l);
    lobbyState = NETPLAY_ROSTER_IDLE;
    CHECK(!pcArenaLobbyPoll(&l) && l.state == NETPLAY_ROSTER_IDLE && l.proposal[0] == 0 && l.agreed.host == 0);

    memset(&lobbyStart, 0, sizeof lobbyStart);
    lobbyStart.host = 1;
    snprintf(lobbyStart.roster, sizeof lobbyStart.roster, "0301");
    lobbyProposal = "0302";
    lobbyState = NETPLAY_ROSTER_REVIEW;
    CHECK(!pcArenaLobbyPoll(&l) && l.state == NETPLAY_ROSTER_REVIEW && !strcmp(l.proposal, "0302"));
    lobbyState = NETPLAY_ROSTER_WAITING;
    CHECK(!pcArenaLobbyPoll(&l) && lobbyStops == 0);
    lobbyState = NETPLAY_ROSTER_FAILED;
    CHECK(!pcArenaLobbyPoll(&l) && !strcmp(l.detail, "no answer") && lobbyStops == 0);

    /* Both confirmed: the lobby closes and the agreed start is launched, once. */
    lobbyState = NETPLAY_ROSTER_READY;
    CHECK(pcArenaLobbyPoll(&l) && l.state == NETPLAY_ROSTER_READY && lobbyStops == 1);
    CHECK(l.agreed.host == 1 && !strcmp(l.agreed.roster, "0301"));
    CHECK(!pcArenaLobbyPoll(&l) && l.state == NETPLAY_ROSTER_IDLE && lobbyStops == 1);
    return 0;
}

int main(void) {
    if (catalog() || teams() || confirm() || lobby()) return 1;
    printf("arena rules: %d checks passed\n", checks);
    return 0;
}
