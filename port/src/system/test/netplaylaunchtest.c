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
 *   i  rosterLobbyRun, connected as host and as guest, closed during the final review: one BYE (end 0) before
 *      the socket closes, and the lobby failed (xg-l72f7)
 *   j  the review agreed, the lobby closed (or the other player gone) in the closing half second: the same
 *   k  the review agreed and nothing closes the lobby: no BYE, and the lobby is ready. The guest gave both
 *      addresses to the join, in the resolver's order
 *   l  no completed handshake (npHost or npJoin gives 0, no address, no socket): no BYE
 *   m  the review's own time limit passes with nobody ready: one BYE before the socket closes
 *   n  connected on terms of another kind of match: one BYE before the socket closes
 *   o  no lobby: its state is idle, and Confirm and Stop do nothing (xg-ltd5h)
 *
 * and the lobby on its own worker, through Start, State, Confirm and Stop as the menu uses them:
 *
 *   p  a pending proposal is shown for review with its records; a Confirm of another proposal, or with one byte
 *      of either record different, does not count; the right one shows waiting, the proposal still given
 *   q  a proposal changed after its Confirm (the loadout, or Player 2's record alone) is reviewed again: the old
 *      Confirm no longer counts, and the packet npSetParty is given is the one confirmed last
 *   r  the final roster, as host and as guest: npFrame is given "ready" only from the Confirm on; not agreed
 *      while one side alone is ready; two more frames once both are, then ready with the final roster and records
 *   s  Stop during a review joins the worker and leaves no lobby; the next one starts with no old proposal and
 *      no old Confirm, also when Start itself closes the one before; in the final review Stop says BYE
 *
 * netplay_launch.c is included whole (the lobby state R, rosterLobbyCheck and rosterLobbyRun are static); the
 * loadout codes are arena_roster.c's. The session, the socket, the clock and the disc are this file's stubs: no
 * network, no waiting, no game data. In p-s the session's stubs hold the worker at known points (hold), so that
 * nothing there depends on which thread is faster. */
#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The lobby's clock: only its own SDL_Delay moves it. Each stub a lobby's loop can call counts in stubCall, so
 * that a loop that never ends fails the test (the longest here, the review's 300 s, takes about 18000). Both are
 * atomic: in p-s they are the lobby's worker's. */
static _Atomic uint64_t clockNs;
static _Atomic int stubCalls;
static void stubCall(void) {
    if (++stubCalls > 100000) {
        fprintf(stderr, "the lobby does not end: %d stub calls\n", stubCalls);
        exit(1);
    }
}
static uint64_t testTicks(void) {
    stubCall();
    return clockNs;
}
static void testDelay(uint32_t ms) {
    stubCall();
    clockNs += ms * 1000000ull;
}
#define SDL_GetTicksNS() testTicks()
#define SDL_Delay(ms) testDelay(ms)

#include "../netplay_launch.c"

#include "extras/disc.h"
#include "extras/files.h"
#include "extras/sprites_enemy.h"
#include "pc_arena.h"

static int checks;
static const char* running = ""; /* the run of i-s a failed check is in */
#define CHECK_CONTEXT fputs(running, stderr)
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

/* What the session's stubs do in rosterLobbyRun (i-n, p-s). All 0, as in a-h: the socket opens, no address
 * resolves and npHost plays the two proposals below. */
typedef struct {
    int noSocket;    /* npOpen fails */
    int resolves;    /* the guest's address resolves */
    int connects;    /* npHost and npJoin give 1, the final roster in the session */
    int mode;        /* ... on these terms (NP_MODE_*) */
    int bothReady;   /* npFrame: both players approve */
    int cancelFrame; /* the npFrame call that finds the lobby closed (0: none) */
    int failFrame;   /* the npFrame call that hears the other player leave (0: none) */
    int cancelIdle;  /* the npIdle call during which it closes (0: none) */
    int leaveIdle;   /* the npIdle call that hears the other player leave (0: none) */
    int held;        /* npHost and npFrame hold the lobby's worker (p-s) */
    int ready1, ready2; /* npFrame: this player approves */
} Script;
static Script script;

/* What the lobby did with its session. */
static struct {
    int frames, idles, closes;
    int byes, byeEnd, byeAfterClose;
    int joins, allAddresses;
    int answer; /* the lobby's check, to the last HELLO (p-s) */
    int ready;  /* what npFrame was last given as this side's input */
} seen;

static const NetAddr resolved[] = {
    {{0x20, 0x01, 0x0D, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}, 7461},
    {{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 192, 0, 2, 1}, 7461},
};

int netResolveHostPortAll(const char* text, NetAddr out[NET_ADDR_MAX]) {
    (void)text;
    if (!script.resolves) return 0;
    memcpy(out, resolved, sizeof resolved);
    return SDL_arraysize(resolved);
}
#define NO_NETWORK "no network in the test"
const char* netError(void) { return NO_NETWORK; }

void npInit(NpSession* s, int host, const char* code, uint64_t compatId, int region) {
    (void)code, (void)compatId, (void)region;
    memset(s, 0, sizeof *s);
    s->host = host;
}
int npOpen(NpSession* s, int port) {
    (void)port;
    if (script.noSocket) SDL_strlcpy(s->why, NO_NETWORK, sizeof s->why);
    return !script.noSocket;
}
void npClose(NpSession* s) {
    (void)s;
    seen.closes++;
}
void npBye(NpSession* s, int end) {
    (void)s;
    seen.byes++;
    seen.byeEnd = end;
    if (seen.closes != 0) seen.byeAfterClose = 1;
}
/* The last packet the lobby sent (d, e). */
static uint8_t sentParty[ARENA_ROSTER_PACKET];
static int sentBytes;
int npSetParty(NpSession* s, const uint8_t* record, int bytes) {
    (void)s;
    sentBytes = bytes > 0 && bytes <= (int)sizeof sentParty ? bytes : 0;
    if (sentBytes != 0) memcpy(sentParty, record, (size_t)sentBytes);
    return 1;
}
/* The session's end, as netplay_core.c leaves it. */
static int over(NpSession* s, int reason, const char* why) {
    s->over = 1;
    s->reason = reason;
    SDL_strlcpy(s->why, why, sizeof s->why);
    return 0;
}

/* The final roster both sides hold once connected (makeCodes: enemies against enemies). */
static uint8_t finalPacket[ARENA_ROSTER_PACKET];
static int finalBytes;
static int connected(NpSession* s) {
    s->terms.mode = script.mode;
    memcpy(s->host ? s->party : s->peerParty, finalPacket, (size_t)finalBytes);
    *(s->host ? &s->partyBytes : &s->peerPartyBytes) = finalBytes;
    return 1;
}

int npJoinAny(NpSession* s, const NetAddr* hosts, int count, uint64_t waitNs) {
    (void)waitNs;
    seen.joins++;
    seen.allAddresses = count == SDL_arraysize(resolved) && memcmp(hosts, resolved, sizeof resolved) == 0;
    return script.connects ? connected(s) : 0;
}
#define CLOSED "lobby closed"

/* A hold of the lobby's worker (p-s): it says that it got here (reached), then waits for the test's own thread
 * to let it go on (goOn). From the one to the other the worker touches nothing, and script, offer, seen and
 * sentParty are the test thread's; the rest of the time they are the worker's. 0 when the lobby is closed
 * meanwhile: netplayRosterLobbyStop joins the worker, so no one could let it go on. The time limits are for a
 * broken lobby alone, the test thread's (reach) the shorter one. */
static SDL_Semaphore *reached, *goOn;
#define WAIT_MS 5 /* one wait, before the other way out is looked at */
#define REACH_MS 30000
#define HOLD_MS 60000
static int hold(const NpSession* s) {
    SDL_SignalSemaphore(reached);
    for (int ms = 0; ms < HOLD_MS; ms += WAIT_MS) {
        if (SDL_WaitSemaphoreTimeout(goOn, WAIT_MS)) return 1;
        if (s->cancel()) return 0;
    }
    fprintf(stderr, "the lobby's worker is held for ever: neither let on nor closed\n");
    exit(1);
}

#define HELD_FRAMES 1000 /* more than r lets on: a lobby that never ends its review ends here */
int npFrame(NpSession* s, uint32_t n, unsigned local, uint64_t hash, unsigned* port1, unsigned* port2) {
    (void)n, (void)hash;
    stubCall();
    *port1 = *port2 = 0;
    seen.ready = (int)local;
    if (++seen.frames == script.cancelFrame) {
        SDL_SetAtomicInt(&R.cancelled, 1);
        return over(s, NP_END_ERROR, CLOSED);
    }
    if (seen.frames == script.failFrame) return over(s, NP_END_LEFT, LEFT);
    if (script.held && (seen.frames > HELD_FRAMES || !hold(s))) return over(s, NP_END_ERROR, CLOSED);
    *port1 = script.bothReady || script.ready1;
    *port2 = script.bothReady || script.ready2;
    return 1;
}
void npIdle(NpSession* s) {
    stubCall();
    if (++seen.idles == script.cancelIdle) SDL_SetAtomicInt(&R.cancelled, 1);
    if (seen.idles == script.leaveIdle) over(s, NP_END_LEFT, LEFT);
}

/* The host's handshake: each proposal through the lobby's check, as a joiner's HELLO goes (the host waits on
 * after a refusal), then the joiner leaves before the last one's review ends: 0, with the session's reason. */
static const char* proposals[2];
static int answers[2];

/* The same on the lobby's worker: held before the joiner's first HELLO and after each one the lobby's check has
 * not taken; every HELLO brings the offer the test thread set last. Taken, it connects both sides on the packet
 * the check gave npSetParty. */
static uint8_t offer[ARENA_ROSTER_PACKET];
static int offerSize;
static int heldHost(NpSession* s) {
    while (hold(s)) {
        int member;
        seen.answer = s->partyCheck(s, offer, offerSize, &member);
        if (seen.answer != 0) continue;
        memcpy(finalPacket, sentParty, (size_t)sentBytes);
        finalBytes = sentBytes;
        return connected(s);
    }
    return over(s, NP_END_ERROR, CLOSED);
}

int npHost(NpSession* s, uint64_t waitNs) {
    (void)waitNs;
    if (script.held) return heldHost(s);
    if (script.connects) return connected(s);
    for (int i = 0; i < 2; i++) {
        int member;
        answers[i] = s->partyCheck(s, (const uint8_t*)proposals[i], (int)strlen(proposals[i]) + 1, &member);
    }
    return over(s, NP_END_LEFT, LEFT);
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
static int gameCodes; /* the running game's code table is read (a mixed lobby needs it) */
int xgPartyGameCodes(uint8_t codes[XG_PARTY_CODE_TABLE]) {
    memset(codes, 0, XG_PARTY_CODE_TABLE);
    return gameCodes;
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
    finalBytes = pcArenaRosterPack(enemyCode, NULL, NULL, finalPacket);
    CHECK(finalBytes > 0);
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

/* ---- i-n: how the lobby's run leaves its session ---- */

static void run(const char* name, int host, Script s) {
    running = name;
    lobby(host, 0);
    if (!host) SDL_strlcpy(R.start.roster, enemyCode, sizeof R.start.roster);
    script = s;
    memset(&seen, 0, sizeof seen);
    stubCalls = 0;
    rosterLobbyRun(NULL);
    memset(&script, 0, sizeof script);
}

/* The lobby failed with this text, and told the other player before its socket closed. */
static int saidBye(const char* detail) {
    CHECK(seen.byes == 1 && seen.byeEnd == 0);
    CHECK(seen.closes == 1 && !seen.byeAfterClose);
    CHECK(R.phase == NETPLAY_ROSTER_FAILED);
    CHECK(!strcmp(R.detail, detail));
    return 0;
}

#define INCOMPLETE "The lobby could not complete."

static int closedInReview(int host) {
    run(host ? "i, host: " : "i, guest: ", host,
        (Script){.resolves = 1, .connects = 1, .mode = NP_MODE_ROSTER, .cancelFrame = 3});
    CHECK(seen.frames == 3 && seen.idles == 0);
    return saidBye(CLOSED);
}

static int closedAfterReview(int host) {
    run(host ? "j, host: " : "j, guest: ", host,
        (Script){.resolves = 1, .connects = 1, .mode = NP_MODE_ROSTER, .bothReady = 1, .cancelIdle = 2});
    CHECK(seen.idles == 2);
    return saidBye(INCOMPLETE);
}

static int leftAfterReview(void) {
    run("j, the other player gone: ", 1,
        (Script){.connects = 1, .mode = NP_MODE_ROSTER, .bothReady = 1, .leaveIdle = 2});
    CHECK(seen.idles == 2);
    return saidBye(LEFT);
}

static int agreedLobby(int host) {
    run(host ? "k, host: " : "k, guest: ", host,
        (Script){.resolves = 1, .connects = 1, .mode = NP_MODE_ROSTER, .bothReady = 1});
    CHECK(seen.idles > 0);
    if (!host) CHECK(seen.joins == 1 && seen.allAddresses);
    CHECK(seen.byes == 0 && seen.closes == 1);
    CHECK(R.phase == NETPLAY_ROSTER_READY && R.detail[0] == 0);
    CHECK(!strcmp(R.start.roster, enemyCode));
    return 0;
}

static int noHandshake(void) {
    proposals[0] = partyCode;
    proposals[1] = enemyCode;
    run("l, npHost: ", 1, (Script){0});
    CHECK(seen.byes == 0 && seen.closes == 1);
    CHECK(R.phase == NETPLAY_ROSTER_FAILED && !strcmp(R.detail, LEFT));
    run("l, npJoin: ", 0, (Script){.resolves = 1});
    CHECK(seen.byes == 0 && seen.closes == 1);
    CHECK(R.phase == NETPLAY_ROSTER_FAILED && !strcmp(R.detail, INCOMPLETE));
    run("l, no address: ", 0, (Script){0});
    CHECK(seen.byes == 0 && seen.closes == 1);
    CHECK(R.phase == NETPLAY_ROSTER_FAILED && !strcmp(R.detail, NO_NETWORK));
    run("l, no socket: ", 1, (Script){.noSocket = 1});
    CHECK(seen.byes == 0 && seen.closes == 0);
    CHECK(R.phase == NETPLAY_ROSTER_FAILED && !strcmp(R.detail, NO_NETWORK));
    return 0;
}

static int reviewTimeLimit(void) {
    uint64_t from = clockNs;
    run("m: ", 1, (Script){.connects = 1, .mode = NP_MODE_ROSTER});
    CHECK(clockNs - from == 300000000000ull && seen.idles == 0);
    return saidBye(INCOMPLETE);
}

static int otherTerms(void) {
    run("n: ", 0, (Script){.resolves = 1, .connects = 1, .mode = NP_MODE_PARTY});
    CHECK(seen.frames == 0);
    return saidBye(INCOMPLETE);
}

/* ---- o: no lobby ---- */

/* What netplayRosterLobbyState gives the menu now. */
static struct {
    int state;
    NetplayStart start;
    char proposal[ARENA_LOADOUT_CODE];
    char detail[200];
} shown;
static int look(void) {
    shown.state = netplayRosterLobbyState(&shown.start, shown.proposal, shown.detail, sizeof shown.detail);
    return shown.state;
}

static int noLobby(void) {
    SDL_Mutex* lock = R.lock;
    running = "o: ";
    lobby(1, 0);
    CHECK(propose(enemyCode) == NP_RECORD_PENDING); /* a review a Confirm would be right for */
    CHECK(R.worker == NULL && look() == NETPLAY_ROSTER_IDLE);
    netplayRosterLobbyConfirm(R.proposal, &R.reviewRecord, &R.reviewSecond);
    CHECK(R.confirmed == 0);
    netplayRosterLobbyStop();
    CHECK(SDL_GetAtomicInt(&R.cancelled) == 0 && R.lock == lock);
    CHECK(R.phase == NETPLAY_ROSTER_REVIEW && look() == NETPLAY_ROSTER_IDLE);
    return 0;
}

/* ---- p-s: the lobby on its own worker, as the menu runs it ---- */

/* The test's own thread waits until the worker is held, or its run has ended. */
enum { STUCK, HELD, ENDED };
static int reach(void) {
    for (int ms = 0; ms < REACH_MS; ms += WAIT_MS) {
        if (SDL_WaitSemaphoreTimeout(reached, WAIT_MS)) return HELD;
        if (look() == NETPLAY_ROSTER_READY || shown.state == NETPLAY_ROSTER_FAILED) return ENDED;
    }
    fprintf(stderr, "%sthe lobby's worker neither reached a hold nor ended\n", running);
    return STUCK;
}

/* Lets the held worker go on, to its next hold or its end. */
static int step(void) {
    SDL_SignalSemaphore(goOn);
    return reach();
}

/* What the menu starts the lobby with, and the setup its player is then to approve. */
typedef struct {
    char code[ARENA_LOADOUT_CODE];
    XgPartyRecord first, second; /* the second all 0 in a lobby that is not mixed */
} Setup;
static NetplayStart menu;
static Setup want;

/* The joiner's offer from the next HELLO on, to a host with a character party (mixed: a saved party on both
 * sides): an enemy of this bank, and its save's count of the first item, which only a mixed lobby's record has.
 * Called with no worker, or with it held. */
static int offerNext(int mixed, int bank, int items) {
    XgPartyRecord guest = partyOf(guestIds);
    ArenaLoadout l;
    char code[ARENA_LOADOUT_CODE];
    guest.m2C8_itemCounts[0] = (unsigned char)items;
    memset(&l, 0, sizeof l);
    l.mixed = mixed != 0;
    l.stage = 3;
    addEnemy(&l, 1, bank);
    CHECK(pcArenaLoadoutEncode(&l, guestIds, code) > 0);
    offerSize = pcArenaRosterPack(code, mixed ? &guest : NULL, NULL, offer);
    CHECK(offerSize > 0);
    memset(&want, 0, sizeof want);
    CHECK(pcArenaLoadoutEncode(&l, hostIds, want.code) > 0);
    want.first = partyOf(hostIds);
    if (mixed) want.second = guest;
    return 0;
}

/* The packet both sides launch with, once `want` is approved. */
static int packWanted(int mixed, uint8_t packet[ARENA_ROSTER_PACKET]) {
    return pcArenaRosterPack(want.code, &want.first, mixed ? &want.second : NULL, packet);
}

/* Start, up to the worker's first hold: the host's before any HELLO, the guest's in the final review's first
 * frame (npJoin does not hold). */
static int begin(int host, int mixed) {
    CHECK(offerNext(mixed, 1, 5) == 0);
    memset(&menu, 0, sizeof menu);
    menu.host = host;
    menu.mixedRoster = mixed;
    menu.hasParty = 1;
    menu.record = host ? want.first : want.second;
    if (!host) {
        SDL_strlcpy(menu.roster, (const char*)offer, sizeof menu.roster);
        finalBytes = packWanted(mixed, finalPacket);
        CHECK(finalBytes > 0);
    } else if (mixed) {
        ArenaLoadout own;
        memset(&own, 0, sizeof own);
        own.mixed = 1;
        own.stage = 3;
        CHECK(pcArenaLoadoutEncode(&own, hostIds, menu.roster) > 0);
    }
    gameCodes = mixed;
    CHECK(netplayRosterLobbyStart(&menu) == 1);
    CHECK(reach() == HELD);
    return 0;
}

/* The menu is given this state, with the setup to approve (or approved). */
static int shows(int state) {
    CHECK(look() == state);
    CHECK(!strcmp(shown.proposal, want.code));
    CHECK(!memcmp(&shown.start.record, &want.first, sizeof want.first));
    CHECK(!memcmp(&shown.start.secondRecord, &want.second, sizeof want.second));
    CHECK(shown.detail[0] == 0);
    return 0;
}

/* The player's Confirm: what the menu was last given, handed back. */
static void confirmShown(void) {
    netplayRosterLobbyConfirm(shown.proposal, &shown.start.record, &shown.start.secondRecord);
}

/* p. Each wrong Confirm has one argument wrong and the other two right. */
static int onlyTheShownSetup(int mixed) {
    char other[ARENA_LOADOUT_CODE];
    int taken = 0;
    CHECK(begin(1, mixed) == 0);
    CHECK(look() == NETPLAY_ROSTER_WAITING && shown.proposal[0] == 0);
    CHECK(step() == HELD && seen.answer == NP_RECORD_PENDING);
    CHECK(shows(NETPLAY_ROSTER_REVIEW) == 0);

    SDL_strlcpy(other, want.code, sizeof other);
    other[strlen(other) - 1] ^= 1;
    netplayRosterLobbyConfirm(other, &want.first, &want.second);
    CHECK(shows(NETPLAY_ROSTER_REVIEW) == 0);
    for (size_t i = 0; i < sizeof want.first; i++) { /* any one byte of the first record */
        XgPartyRecord wrong = want.first;
        ((uint8_t*)&wrong)[i] ^= 1;
        netplayRosterLobbyConfirm(want.code, &wrong, &want.second);
        taken += look() != NETPLAY_ROSTER_REVIEW;
    }
    CHECK(taken == 0);
    for (size_t i = 0; i < sizeof want.second; i++) { /* ... and of the second */
        XgPartyRecord wrong = want.second;
        ((uint8_t*)&wrong)[i] ^= 1;
        netplayRosterLobbyConfirm(want.code, &want.first, &wrong);
        taken += look() != NETPLAY_ROSTER_REVIEW;
    }
    CHECK(taken == 0);
    CHECK(step() == HELD && seen.answer == NP_RECORD_PENDING); /* the next HELLO: still to be approved */
    CHECK(shows(NETPLAY_ROSTER_REVIEW) == 0);

    confirmShown();
    CHECK(shows(NETPLAY_ROSTER_WAITING) == 0);
    CHECK(step() == HELD && seen.answer == 0);
    return 0;
}

/* q. First another enemy; in a mixed lobby then the same loadout from a changed save: its record alone. */
static int changedAfterConfirm(int mixed) {
    uint8_t packet[ARENA_ROSTER_PACKET];
    CHECK(begin(1, mixed) == 0);
    CHECK(step() == HELD && seen.answer == NP_RECORD_PENDING);
    for (int change = 0; change <= mixed; change++) {
        CHECK(shows(NETPLAY_ROSTER_REVIEW) == 0);
        confirmShown();
        CHECK(shows(NETPLAY_ROSTER_WAITING) == 0);
        const Setup old = want;
        CHECK(offerNext(mixed, 2, 5 + change) == 0);
        CHECK((strcmp(old.code, want.code) == 0) == change);
        CHECK(step() == HELD && seen.answer == NP_RECORD_PENDING);
        CHECK(shows(NETPLAY_ROSTER_REVIEW) == 0);
        netplayRosterLobbyConfirm(old.code, &old.first, &old.second);
        CHECK(shows(NETPLAY_ROSTER_REVIEW) == 0);
        CHECK(step() == HELD && seen.answer == NP_RECORD_PENDING);
    }
    CHECK(shows(NETPLAY_ROSTER_REVIEW) == 0 && sentBytes == 0);
    confirmShown();
    CHECK(step() == HELD && seen.answer == 0);
    CHECK(sentBytes > 0 && sentBytes == packWanted(mixed, packet));
    CHECK(!memcmp(sentParty, packet, (size_t)sentBytes));
    return 0;
}

/* r. A mixed lobby: its final roster and both records differ from what either side started with. */
static int finalAgreement(int host) {
    CHECK(begin(host, 1) == 0);
    if (host) {
        CHECK(step() == HELD && seen.answer == NP_RECORD_PENDING);
        CHECK(shows(NETPLAY_ROSTER_REVIEW) == 0);
        confirmShown();
        CHECK(step() == HELD && seen.answer == 0); /* the final roster is the one confirmed: ready at once */
    } else {
        for (int i = 0; i < 3; i++) { /* the guest sees it for the first time */
            CHECK(shows(NETPLAY_ROSTER_REVIEW) == 0 && seen.ready == 0);
            CHECK(step() == HELD);
        }
        confirmShown();
        CHECK(seen.ready == 0);
        CHECK(step() == HELD);
    }
    CHECK(seen.ready == 1);
    CHECK(shows(NETPLAY_ROSTER_WAITING) == 0);

    for (int player = 1; player <= 2; player++) { /* one side alone, then only the other */
        script.ready1 = player == 1;
        script.ready2 = player == 2;
        for (int i = 0; i < 50; i++) {
            const int before = seen.frames;
            CHECK(step() == HELD && seen.frames == before + 1);
            CHECK(look() == NETPLAY_ROSTER_WAITING && seen.ready == 1);
        }
    }
    script.ready1 = script.ready2 = 1;
    const int both = seen.frames; /* the held frame: the first to give both */
    CHECK(step() == HELD);
    CHECK(step() == HELD && seen.frames == both + 2);
    CHECK(shows(NETPLAY_ROSTER_WAITING) == 0);
    CHECK(step() == ENDED);
    CHECK(shows(NETPLAY_ROSTER_READY) == 0);
    CHECK(!strcmp(shown.start.roster, want.code) && shown.start.hasParty == 1);
    CHECK(netplayRosterLobbyBusy());
    netplayRosterLobbyStop();
    CHECK(!netplayRosterLobbyBusy() && look() == NETPLAY_ROSTER_IDLE);
    CHECK(seen.frames == both + 2 && seen.byes == 0 && seen.closes == 1);
    return 0;
}

/* A lobby just started: nothing of the one before it, and the same offer is to be approved again. */
static int startsFresh(void) {
    CHECK(look() == NETPLAY_ROSTER_WAITING);
    CHECK(shown.proposal[0] == 0 && shown.detail[0] == 0);
    CHECK(step() == HELD && seen.answer == NP_RECORD_PENDING);
    return shows(NETPLAY_ROSTER_REVIEW);
}

/* s. No one lets the held worker go on: the cancel alone ends its hold. */
static int stoppedInReview(int mixed) {
    CHECK(begin(1, mixed) == 0);
    CHECK(startsFresh() == 0);
    netplayRosterLobbyStop();
    CHECK(look() == NETPLAY_ROSTER_IDLE && R.lock == NULL);
    CHECK(seen.closes == 1 && seen.frames == 0); /* the worker ran to its end */
    CHECK(R.phase == NETPLAY_ROSTER_FAILED && !strcmp(R.detail, CLOSED));

    CHECK(netplayRosterLobbyStart(&menu) == 1 && reach() == HELD);
    CHECK(startsFresh() == 0);
    confirmShown();
    CHECK(shows(NETPLAY_ROSTER_WAITING) == 0);

    CHECK(netplayRosterLobbyStart(&menu) == 1 && reach() == HELD); /* over a running lobby: Start stops it */
    CHECK(seen.closes == 2);
    CHECK(startsFresh() == 0);
    return 0;
}

/* s, connected as guest, before its Confirm or after it. */
static int stoppedInFinalReview(int confirmed) {
    CHECK(begin(0, 1) == 0);
    CHECK(shows(NETPLAY_ROSTER_REVIEW) == 0);
    if (confirmed) {
        confirmShown();
        CHECK(step() == HELD && seen.ready == 1);
    }
    netplayRosterLobbyStop();
    CHECK(look() == NETPLAY_ROSTER_IDLE && seen.frames == 1 + confirmed);
    return saidBye(CLOSED);
}

/* A failed lobby stops counting as busy before Stop while keeping its failure
 * detail for the Online page, and either Stop or a fresh Start cleans it up. */
static int failedBeforeStop(int unused) {
    (void)unused;
    CHECK(begin(1, 0) == 0);
    CHECK(look() == NETPLAY_ROSTER_WAITING && netplayRosterLobbyBusy());
    CHECK(step() == HELD && seen.answer == NP_RECORD_PENDING);
    CHECK(shows(NETPLAY_ROSTER_REVIEW) == 0 && netplayRosterLobbyBusy());
    confirmShown();
    CHECK(step() == HELD && seen.answer == 0);
    CHECK(netplayRosterLobbyBusy());
    script.failFrame = seen.frames + 1;
    CHECK(step() == ENDED);
    CHECK(!netplayRosterLobbyBusy());
    CHECK(look() == NETPLAY_ROSTER_FAILED && !strcmp(shown.detail, LEFT));
    netplayRosterLobbyStop();
    CHECK(!netplayRosterLobbyBusy() && look() == NETPLAY_ROSTER_IDLE);

    /* Start directly after a failed lobby stops the old worker and starts fresh. */
    script.failFrame = 0;
    CHECK(begin(1, 0) == 0 && netplayRosterLobbyBusy());
    CHECK(step() == HELD && seen.answer == NP_RECORD_PENDING);
    CHECK(shows(NETPLAY_ROSTER_REVIEW) == 0);
    confirmShown();
    CHECK(step() == HELD && seen.answer == 0);
    script.failFrame = seen.frames + 1;
    CHECK(step() == ENDED && !netplayRosterLobbyBusy());
    CHECK(look() == NETPLAY_ROSTER_FAILED && !strcmp(shown.detail, LEFT));
    script.failFrame = 0;
    CHECK(netplayRosterLobbyStart(&menu) == 1 && reach() == HELD);
    CHECK(netplayRosterLobbyBusy() && startsFresh() == 0);
    return 0;
}

/* One case with the stubs' holds on. A failed check leaves its worker held: it is stopped here, and what the two
 * threads had still to say to each other forgotten, before the next case. */
static int onWorker(const char* name, int (*body)(int), int arg) {
    running = name;
    script = (Script){.resolves = 1, .connects = 1, .mode = NP_MODE_ROSTER, .held = 1};
    memset(&seen, 0, sizeof seen);
    sentBytes = 0;
    stubCalls = 0;
    int failed = body(arg);
    netplayRosterLobbyStop();
    while (SDL_TryWaitSemaphore(reached)) {}
    while (SDL_TryWaitSemaphore(goOn)) {}
    memset(&script, 0, sizeof script);
    gameCodes = 0;
    running = "";
    return failed;
}

static int workerCases(void) {
    int failed = 0;
    reached = SDL_CreateSemaphore(0);
    goOn = SDL_CreateSemaphore(0);
    CHECK(reached != NULL && goOn != NULL);
    failed += onWorker("p: ", onlyTheShownSetup, 0);
    failed += onWorker("p, mixed: ", onlyTheShownSetup, 1);
    failed += onWorker("q: ", changedAfterConfirm, 0);
    failed += onWorker("q, mixed: ", changedAfterConfirm, 1);
    failed += onWorker("r, host: ", finalAgreement, 1);
    failed += onWorker("r, guest: ", finalAgreement, 0);
    failed += onWorker("s: ", stoppedInReview, 0);
    failed += onWorker("s, mixed: ", stoppedInReview, 1);
    failed += onWorker("s, final review: ", stoppedInFinalReview, 0);
    failed += onWorker("s, final review, confirmed: ", stoppedInFinalReview, 1);
    failed += onWorker("failed, before Stop: ", failedBeforeStop, 0);
    SDL_DestroySemaphore(reached);
    SDL_DestroySemaphore(goOn);
    return failed;
}

int main(void) {
    R.lock = SDL_CreateMutex();
    if (R.lock == NULL) {
        fprintf(stderr, "SDL_CreateMutex: %s\n", SDL_GetError());
        return 1;
    }
    int failed = makeCodes();
    const int codes = failed == 0;
    if (codes) {
        failed += refusedThenReview();
        failed += laterFailure();
        failed += rawFraming();
        failed += hostParty();
        failed += hostItems();
        failed += guestFinal();
        failed += mixedOffers();
        failed += closedInReview(1);
        failed += closedInReview(0);
        failed += closedAfterReview(1);
        failed += closedAfterReview(0);
        failed += leftAfterReview();
        failed += agreedLobby(1);
        failed += agreedLobby(0);
        failed += noHandshake();
        failed += reviewTimeLimit();
        failed += otherTerms();
        failed += noLobby();
        running = "";
    }
    SDL_DestroyMutex(R.lock); /* a lobby on a worker has its own, Start's */
    R.lock = NULL;
    if (codes) failed += workerCases();
    failed += statusLines();
    printf("netplaylaunchtest: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
