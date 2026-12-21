/* The online roster lobby's proposal check (system/netplay_launch.c, xg-8dmmf). A host with no saved party
 * refuses a joiner's proposal that needs one (Player 1's side empty) and says why in the lobby's detail; the
 * host keeps hosting, and a later proposal it can review clears that text, so a lobby that fails after it
 * shows its own reason, not the old refusal's.
 *
 *   a  rosterLobbyCheck alone: the refusal, then an enemies-against-enemies proposal under review
 *   b  rosterLobbyRun on this thread: the same two proposals through the handshake, then the joiner leaves
 *      during the review; the menu's text is the session's reason
 *
 * netplay_launch.c is included whole (the lobby state R, rosterLobbyCheck and rosterLobbyRun are static); the
 * loadout codes are arena_roster.c's. The session, the socket and the disc are this file's stubs: no network,
 * no game data. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../netplay_launch.c"

#include "extras/disc.h"
#include "extras/files.h"
#include "extras/sprites_enemy.h"
#include "pc_arena.h"

static int checks;
#include "test/check.h"

#define LEFT "the other player left (the test's npHost)"

/* ---- what netplay_launch.c calls ---- */

GameState gameState;
uint64_t netplayCompatibilityId(void) { return 1; }
int netplayMenuConnect(const NetplayStart* start) {
    (void)start;
    return 0;
}
void netplayMenuCancel(void) {}
int netResolveHostPort(const char* text, NetAddr* out) {
    (void)text, (void)out;
    return 0;
}
const char* netError(void) { return "no network in the test"; }

void npInit(NpSession* s, int host, const char* code, uint64_t compatId, int region) {
    (void)code, (void)compatId, (void)region;
    memset(s, 0, sizeof *s);
    s->host = host;
}
int npOpen(NpSession* s, int port) {
    (void)s, (void)port;
    return 1;
}
void npClose(NpSession* s) { (void)s; }
int npSetParty(NpSession* s, const uint8_t* record, int bytes) {
    (void)s, (void)record, (void)bytes;
    return 1;
}
int npJoin(NpSession* s, const NetAddr* host, uint64_t waitNs) {
    (void)s, (void)host, (void)waitNs;
    return 0;
}
int npFrame(NpSession* s, uint32_t n, unsigned local, uint64_t hash, unsigned* port1, unsigned* port2) {
    (void)s, (void)n, (void)local, (void)hash;
    *port1 = *port2 = 0;
    return 0;
}
void npIdle(NpSession* s) { (void)s; }

/* The host's handshake: each proposal through the lobby's check, as a joiner's HELLO goes (the host waits on
 * after a refusal), then the joiner leaves before the last one's review ends: 0, with the session's reason. */
static const char* proposals[2];
static int answers[2];
int npHost(NpSession* s, uint64_t waitNs) {
    (void)waitNs;
    for (int i = 0; i < 2; i++) {
        int member;
        answers[i] = s->partyCheck(s, (const uint8_t*)proposals[i], (int)strlen(proposals[i]) + 1, &member);
    }
    s->over = 1;
    s->reason = NP_END_LEFT;
    SDL_strlcpy(s->why, LEFT, sizeof s->why);
    return 0;
}

/* ---- what arena_roster.c calls (none of it in these codes) ---- */

XgDisc* xgDiscOpen(const char* path, const char** why) {
    (void)path;
    if (why != NULL) *why = "no disc in the test";
    return NULL;
}
void xgDiscClose(XgDisc* d) { (void)d; }
int xgDiscFileEntry(const XgDisc* d, int dir, int file) {
    (void)d, (void)dir, (void)file;
    return -1;
}
uint8_t* xgDiscReadEntry(XgDisc* d, int index, int* size) {
    (void)d, (void)index;
    if (size != NULL) *size = 0;
    return NULL;
}
int xgTimParse(const uint8_t* data, int size, XgTim* out) {
    (void)data, (void)size, (void)out;
    return 0;
}
int xgEnemySpriteGet(const uint8_t* data, int size, int slot, XgEnemySprite* out) {
    (void)data, (void)size, (void)slot, (void)out;
    return 0;
}
const char* cdSwapPath(int which) {
    (void)which;
    return NULL;
}
int pcArenaStageCount(void) { return 0; }
int pcArenaStageId(int i) {
    (void)i;
    return -1;
}
int pcArenaLoadoutReady(const ArenaLoadoutReview* review) {
    (void)review;
    return 0;
}
int pcArenaMatchAvailable(const char** why) {
    (void)why;
    return 0;
}
int pcArenaMatchStart(int kind, int table, int config, const int party[3], int fromSave) {
    (void)kind, (void)table, (void)config, (void)party, (void)fromSave;
    return 0;
}
int pcArenaMatchStartSaved(int kind, int table, int config, const XgPartyRecord* party) {
    (void)kind, (void)table, (void)config, (void)party;
    return 0;
}
int pcArenaMatchKind(void) { return 0; }
int pcVersusStage(unsigned char party[3], unsigned char places[3]) {
    memset(party, 0, 3);
    memset(places, 0, 3);
    return 0;
}
int xgPartyCheck(const XgPartyRecord* r, const uint8_t* codes, XgPartyWhy* why) {
    (void)r, (void)codes, (void)why;
    return XG_PARTY_OK;
}
int xgPartyImageCodes(const char* path, uint8_t codes[XG_PARTY_CODE_TABLE]) {
    (void)path, (void)codes;
    return 0;
}
int xgPartyGameCodes(uint8_t codes[XG_PARTY_CODE_TABLE]) {
    (void)codes;
    return 0;
}

/* ---- the joiner's two proposals ---- */

/* Its own party against an enemy (Player 1's side empty: the host's save would fill it), and an enemy
 * against an enemy (no save needed). */
static char partyCode[ARENA_LOADOUT_CODE], enemyCode[ARENA_LOADOUT_CODE];

static void addEnemy(ArenaLoadout* l, int side, int bank) {
    ArenaEnemyTeam* t = &l->side[side];
    t->enemy[t->count] = (ArenaEnemy){(unsigned char)bank, 0};
    for (int s = 0; s < ARENA_ROSTER_STATS; s++) t->multiplier[t->count][s] = 100;
    t->count++;
}

static int makeCodes(void) {
    ArenaLoadout l;
    int party[3] = {0, 1, 255};
    memset(&l, 0, sizeof l);
    l.stage = 3;
    addEnemy(&l, 1, 1);
    CHECK(pcArenaLoadoutEncode(&l, party, partyCode) > 0);
    addEnemy(&l, 0, 2);
    CHECK(pcArenaLoadoutEncode(&l, party, enemyCode) > 0);
    return 0;
}

/* The lobby as netplayRosterLobbyStart leaves it, without its thread: hosting, no saved party. */
static void hostWithoutSave(void) {
    memset(&R.start, 0, sizeof R.start);
    R.start.host = 1;
    R.haveCodes = 0;
    R.proposal[0] = R.detail[0] = 0;
    R.phase = NETPLAY_ROSTER_WAITING;
    R.confirmed = 0;
    SDL_SetAtomicInt(&R.cancelled, 0);
}

static int propose(const char* code) {
    NpSession s;
    int member;
    memset(&s, 0, sizeof s);
    s.host = 1;
    return rosterLobbyCheck(&s, (const uint8_t*)code, (int)strlen(code) + 1, &member);
}

/* ---- a: the check alone ---- */

static int refusedThenReview(void) {
    hostWithoutSave();
    CHECK(propose(partyCode) == XG_PARTY_BAD_MEMBERS);
    CHECK(R.phase == NETPLAY_ROSTER_FAILED && R.detail[0] != 0);
    CHECK(propose(enemyCode) == NP_RECORD_PENDING);
    CHECK(R.phase == NETPLAY_ROSTER_REVIEW && !strcmp(R.proposal, enemyCode));
    CHECK(R.detail[0] == 0);
    return 0;
}

/* ---- b: the lobby's run, its later failure's own reason ---- */

static int laterFailure(void) {
    hostWithoutSave();
    proposals[0] = partyCode;
    proposals[1] = enemyCode;
    CHECK(rosterLobbyRun(NULL) == 0);
    CHECK(answers[0] == XG_PARTY_BAD_MEMBERS && answers[1] == NP_RECORD_PENDING);
    CHECK(R.phase == NETPLAY_ROSTER_FAILED);
    CHECK(!strcmp(R.detail, LEFT));
    return 0;
}

int main(void) {
    R.lock = SDL_CreateMutex();
    if (R.lock == NULL) {
        fprintf(stderr, "SDL_CreateMutex: %s\n", SDL_GetError());
        return 1;
    }
    int failed = makeCodes() || refusedThenReview() || laterFailure();
    SDL_DestroyMutex(R.lock);
    R.lock = NULL;
    if (failed) return 1;
    printf("netplaylaunchtest: %d checks passed\n", checks);
    return 0;
}
