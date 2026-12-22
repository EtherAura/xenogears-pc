/* The online roster lobby's proposal check (system/netplay_launch.c, xg-8dmmf). A host with no saved party
 * refuses a joiner's proposal that needs one (Player 1's side empty) and says why in the lobby's detail; the
 * host keeps hosting, and a later proposal it can review clears that text, so a lobby that fails after it
 * shows its own reason, not the old refusal's.
 *
 *   a  rosterLobbyCheck alone: the refusal, then an enemies-against-enemies proposal under review
 *   b  rosterLobbyRun on this thread: the same two proposals through the handshake, then the joiner leaves
 *      during the review; the menu's text is the session's reason
 *   c  the host refuses a raw code that is not NUL-terminated or has the wrong byte count (xg-75lsi)
 *   d  host, character party: the proposal under review with the host's party, then once confirmed the
 *      packet npSetParty is given unpacks to the reviewed code and the host's record
 *   e  host, enemies against enemies: the host's items replace side 0's in the reviewed code
 *   f  guest: a final offer that differs from its proposal only in side 0's items or the party's ids is
 *      accepted; a different stage or side-1 team is refused
 *   g  mixed: the host refuses a guest offer with side-0 enemies; the guest refuses a final offer whose
 *      second record is not its own
 *   h  the session's status lines (netplayMenuStatus) and what netplaySession* report after each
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
/* The last packet the lobby sent (d, e). */
static uint8_t sentParty[ARENA_ROSTER_PACKET];
static int sentBytes;
int npSetParty(NpSession* s, const uint8_t* record, int bytes) {
    (void)s;
    sentBytes = bytes > 0 && bytes <= (int)sizeof sentParty ? bytes : 0;
    if (sentBytes != 0) memcpy(sentParty, record, (size_t)sentBytes);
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

/* ---- c-g: the offers, one at a time ---- */

static const int hostIds[3] = {3, 4, 255}, guestIds[3] = {0, 1, 255};

static XgPartyRecord partyOf(const int ids[3]) {
    XgPartyRecord r;
    memset(&r, 0, sizeof r);
    for (int i = 0; i < XG_PARTY_MEMBERS; i++) {
        r.m4_members[i] = (unsigned char)ids[i];
        if (ids[i] != 255) r.m3_count++;
    }
    return r;
}

/* The lobby as netplayRosterLobbyStart leaves it, without its thread. */
static void lobby(int host, int mixed) {
    memset(&R.start, 0, sizeof R.start);
    R.start.host = host;
    R.start.mixedRoster = mixed;
    memset(R.codes, 0, sizeof R.codes);
    R.haveCodes = mixed;
    R.proposal[0] = R.detail[0] = 0;
    memset(&R.reviewRecord, 0, sizeof R.reviewRecord);
    memset(&R.reviewSecond, 0, sizeof R.reviewSecond);
    R.phase = NETPLAY_ROSTER_WAITING;
    R.confirmed = 0;
    SDL_SetAtomicInt(&R.cancelled, 0);
    sentBytes = 0;
}

static int offerBytes(int host, const void* data, int bytes) {
    NpSession s;
    int member;
    memset(&s, 0, sizeof s);
    s.host = host;
    return rosterLobbyCheck(&s, (const uint8_t*)data, bytes, &member);
}

/* A loadout packed as the other peer sends it: -100 when the test's own loadout is not valid. */
static int offerLoadout(int host, const ArenaLoadout* l, const int ids[3], const XgPartyRecord* first,
                        const XgPartyRecord* second) {
    char code[ARENA_LOADOUT_CODE];
    uint8_t packet[ARENA_ROSTER_PACKET];
    if (pcArenaLoadoutEncode(l, ids, code) <= 0) return -100;
    int bytes = pcArenaRosterPack(code, first, second, packet);
    if (bytes <= 0) return -100;
    return offerBytes(host, packet, bytes);
}

static int rawFraming(void) {
    char twoNuls[ARENA_LOADOUT_CODE + 2];
    int n = (int)strlen(enemyCode);
    lobby(1, 0);
    memset(twoNuls, 0, sizeof twoNuls);
    memcpy(twoNuls, enemyCode, (size_t)n);
    CHECK(offerBytes(1, enemyCode, n) == 1);      /* no NUL */
    CHECK(offerBytes(1, twoNuls, n + 2) == 1);    /* a byte too many */
    CHECK(offerBytes(1, enemyCode, 0) == 1);
    CHECK(R.phase == NETPLAY_ROSTER_WAITING && R.proposal[0] == 0);
    CHECK(offerBytes(1, enemyCode, n + 1) == NP_RECORD_PENDING);
    CHECK(R.phase == NETPLAY_ROSTER_REVIEW && !strcmp(R.proposal, enemyCode));
    return 0;
}

static int hostParty(void) {
    XgPartyRecord host = partyOf(hostIds), got;
    char expect[ARENA_LOADOUT_CODE], code[ARENA_LOADOUT_CODE];
    ArenaLoadout l;
    int ids[3];
    lobby(1, 0);
    R.start.hasParty = 1;
    R.start.record = host;
    CHECK(pcArenaLoadoutDecode(partyCode, &l, ids));
    CHECK(pcArenaLoadoutEncode(&l, hostIds, expect) > 0);
    CHECK(propose(partyCode) == NP_RECORD_PENDING);
    CHECK(R.phase == NETPLAY_ROSTER_REVIEW && !strcmp(R.proposal, expect));
    CHECK(!memcmp(&R.reviewRecord, &host, sizeof host) && sentBytes == 0);
    R.confirmed = 1;
    CHECK(propose(partyCode) == 0);
    CHECK(sentBytes > 0);
    CHECK(pcArenaRosterUnpack(sentParty, sentBytes, NULL, code, &got, NULL));
    CHECK(!strcmp(code, expect));
    CHECK(!memcmp(&got, &host, sizeof host));
    return 0;
}

static int hostItems(void) {
    ArenaLoadout l, got;
    int ids[3];
    char code[ARENA_LOADOUT_CODE];
    lobby(1, 0);
    for (int i = 0; i < ARENA_ROSTER_ITEMS; i++) R.start.rosterHostItems[i] = (uint8_t)(1 + i % 7);
    CHECK(pcArenaLoadoutDecode(enemyCode, &l, ids));
    l.side[0].items[0] = 9; /* the guest's own, replaced */
    l.side[1].items[2] = 4; /* kept */
    CHECK(pcArenaLoadoutEncode(&l, guestIds, code) > 0);
    CHECK(propose(code) == NP_RECORD_PENDING);
    CHECK(pcArenaLoadoutDecode(R.proposal, &got, ids));
    CHECK(!memcmp(got.side[0].items, R.start.rosterHostItems, ARENA_ROSTER_ITEMS));
    CHECK(!memcmp(got.side[1].items, l.side[1].items, ARENA_ROSTER_ITEMS));
    CHECK(got.stage == l.stage && got.side[0].count == 1 && got.side[1].count == 1);
    R.confirmed = 1;
    CHECK(propose(code) == 0);
    CHECK(sentBytes == (int)strlen(R.proposal) + 1 && !memcmp(sentParty, R.proposal, (size_t)sentBytes));
    return 0;
}

static int guestFinal(void) {
    XgPartyRecord host = partyOf(hostIds);
    ArenaLoadout l, changed;
    int ids[3];

    lobby(0, 0); /* enemies against enemies: the host adds its items */
    SDL_strlcpy(R.start.roster, enemyCode, sizeof R.start.roster);
    CHECK(pcArenaLoadoutDecode(enemyCode, &l, ids));
    changed = l;
    for (int i = 0; i < ARENA_ROSTER_ITEMS; i++) changed.side[0].items[i] = (uint8_t)(1 + i % 5);
    CHECK(offerLoadout(0, &changed, ids, NULL, NULL) == 0);
    changed.stage = 4;
    CHECK(offerLoadout(0, &changed, ids, NULL, NULL) == 1);

    lobby(0, 0); /* a character party: the host's members and record */
    SDL_strlcpy(R.start.roster, partyCode, sizeof R.start.roster);
    CHECK(pcArenaLoadoutDecode(partyCode, &l, ids));
    CHECK(offerLoadout(0, &l, hostIds, &host, NULL) == 0);
    changed = l;
    changed.stage = 4;
    CHECK(offerLoadout(0, &changed, hostIds, &host, NULL) == 1);
    changed = l;
    changed.side[1].enemy[0].bank = 2;
    CHECK(offerLoadout(0, &changed, hostIds, &host, NULL) == 1);
    changed = l;
    addEnemy(&changed, 1, 2);
    CHECK(offerLoadout(0, &changed, hostIds, &host, NULL) == 1);
    return 0;
}

static int mixedOffers(void) {
    XgPartyRecord host = partyOf(hostIds), guest = partyOf(guestIds), other;
    int otherIds[3] = {0, 2, 255};
    ArenaLoadout mine, offer;

    /* the host: its own side 0 and stage, the guest's side 1 */
    lobby(1, 1);
    R.start.hasParty = 1;
    R.start.record = host;
    memset(&mine, 0, sizeof mine);
    mine.mixed = 1;
    mine.stage = 3;
    CHECK(pcArenaLoadoutEncode(&mine, hostIds, R.start.roster) > 0);
    memset(&offer, 0, sizeof offer);
    offer.mixed = 1;
    addEnemy(&offer, 0, 2);
    addEnemy(&offer, 1, 1);
    CHECK(offerLoadout(1, &offer, guestIds, &guest, NULL) == 1); /* side-0 enemies */
    CHECK(R.phase == NETPLAY_ROSTER_WAITING);
    offer.side[0].count = 0;
    CHECK(offerLoadout(1, &offer, guestIds, &guest, NULL) == NP_RECORD_PENDING);
    CHECK(R.phase == NETPLAY_ROSTER_REVIEW);
    CHECK(!memcmp(&R.reviewRecord, &host, sizeof host) && !memcmp(&R.reviewSecond, &guest, sizeof guest));

    /* the guest: the host's final carries both records, the second its own */
    lobby(0, 1);
    R.start.hasParty = 1;
    R.start.record = guest;
    memset(&mine, 0, sizeof mine);
    mine.mixed = 1;
    addEnemy(&mine, 1, 1);
    CHECK(pcArenaLoadoutEncode(&mine, guestIds, R.start.roster) > 0);
    offer = mine;
    offer.stage = 3;
    CHECK(offerLoadout(0, &offer, hostIds, &host, &guest) == 0);
    other = partyOf(otherIds);
    CHECK(offerLoadout(0, &offer, hostIds, &host, &other) == 1);
    return 0;
}

/* ---- h: the status lines ---- */

static int statusLines(void) {
    int reason, member;
    L.lock = SDL_CreateMutex();
    CHECK(L.lock != NULL);
    netplayMenuStatus("hosting 7000");
    CHECK(netplaySessionState() == NETPLAY_HOSTING && !strcmp(netplaySessionDetail(), "7000"));
    netplayMenuStatus("ready"); /* only after connected */
    CHECK(netplaySessionState() == NETPLAY_HOSTING);
    netplayMenuStatus("connected player2:7000 4");
    CHECK(netplaySessionState() == NETPLAY_LOADING);
    CHECK(!strcmp(netplaySessionDetail(), "player2:7000") && netplaySessionDelay() == 4);
    netplayMenuStatus("ready");
    CHECK(netplaySessionState() == NETPLAY_CONNECTED);
    netplayMenuStatus("paused");
    CHECK(netplaySessionPaused() == 1);
    netplayMenuStatus("back");
    CHECK(netplaySessionPaused() == 0);
    netplayMenuStatus("lost");
    CHECK(netplaySessionLost() == 1);
    netplayMenuStatus("resumed");
    CHECK(netplaySessionLost() == 0);
    CHECK(!netplaySessionRefusedParty(&reason, &member));
    netplayMenuStatus("refused party 3 5");
    CHECK(netplaySessionRefusedParty(&reason, &member) && reason == 3 && member == 5);
    netplayMenuStatus("refused party 2");
    CHECK(netplaySessionRefusedParty(&reason, &member) && reason == 2 && member == 255);
    netplayMenuStatus("refused party 0 4"); /* no reason: ignored */
    CHECK(netplaySessionRefusedParty(&reason, &member) && reason == 2 && member == 255);
    netplayMenuStatus("paused");
    netplayMenuStatus("lost");
    netplayMenuStatus("over desync 1234");
    CHECK(netplaySessionState() == NETPLAY_OVER && !strcmp(netplaySessionDetail(), "desync 1234"));
    CHECK(!netplaySessionPaused() && !netplaySessionLost());
    SDL_DestroyMutex(L.lock);
    L.lock = NULL;
    return 0;
}

int main(void) {
    R.lock = SDL_CreateMutex();
    if (R.lock == NULL) {
        fprintf(stderr, "SDL_CreateMutex: %s\n", SDL_GetError());
        return 1;
    }
    int failed = makeCodes();
    if (failed == 0) {
        failed += refusedThenReview();
        failed += laterFailure();
        failed += rawFraming();
        failed += hostParty();
        failed += hostItems();
        failed += guestFinal();
        failed += mixedOffers();
    }
    failed += statusLines();
    SDL_DestroyMutex(R.lock);
    R.lock = NULL;
    printf("netplaylaunchtest: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
