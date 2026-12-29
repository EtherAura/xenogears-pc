#ifndef PORT_SYSTEM_NETPLAY_CORE_H
#define PORT_SYSTEM_NETPLAY_CORE_H

/*
 * Netplay's protocol and lockstep (netplay_core.c), apart from the game:
 * the packets and their tags, the handshake, the input queue and the state
 * hashes' comparison. netplay.c puts it to the game (the pads, the state it
 * hashes, the session's start and end); the unit test runs two of these over
 * a loopback pair (port/src/system/test/netplaytest.c).
 *
 * Nothing here quits or shows anything: a session that ends (the other side
 * left or went silent, a desync, another disc) sets `over` and `why`, and
 * the call returns 0.
 */

#include <stddef.h>
#include <stdint.h>

#include "net.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NP_MAGIC 0x504E4758u /* "XGNP" */
#define NP_VERSION 9 /* 4: the battle music among the settings (xg-htn.35.146); 5: the opponent's HP (.143);
                      * 6: party vs party (.143: NP_PARTY pages, the parties' hashes in HELLO and WELCOME,
                      * the stage among the settings), 7: shared enemy loadouts use the same record pages,
                      * 8: COM sides among the settings (xg-9rjj), 9: the cheats among them (xg-htn.35.170) */
#define NP_VERSION_OLDEST 3 /* the first of the 80-byte packets: a peer from 3 on is told "another build" */
#define NP_PACKET 80
#define NP_TAG 72 /* the tag's place: SipHash-2-4 of bytes 0..71 */
#define NP_RING 256
#define NP_INPUTS 8 /* each INPUT carries the inputs of its frame and the 7 before */
#define NP_PAGE 18 /* settings per SETTINGS packet */
#define NP_SETTINGS_PAGES 3
#define NP_SETTINGS_MAX (NP_SETTINGS_PAGES * NP_PAGE)
/* Party vs party: each side's party record (netplay.c: card/party.h; bytes
 * here) in PARTY pages of NP_PARTY_DATA bytes, at most NP_PARTY_MAX bytes */
#define NP_PARTY_DATA 44
#define NP_PARTY_MAX 2560 /* shared mixed roster terms and two saved parties */
#define NP_PARTY_PAGES ((NP_PARTY_MAX + NP_PARTY_DATA - 1) / NP_PARTY_DATA)

enum { NP_HELLO = 1, NP_WELCOME, NP_INPUT, NP_BYE, NP_SETTINGS, NP_PARTY };
enum {
    NP_REFUSE_NONE,
    NP_REFUSE_BUILD,
    NP_REFUSE_REGION,
    NP_REFUSE_BUSY,
    NP_REFUSE_PICK,
    NP_REFUSE_NO_PARTY, /* party vs party, and the HELLO brought no party */
    NP_REFUSE_PARTY,    /* ... its party failed the check (WELCOME 36: the reason, 37: the member's place) */
    NP_REFUSE_MODE,     /* the joiner asked for Gear Battling or for a minigame and the host chose another mode,
                         * or the host plays a minigame and the joiner did not ask for one */
};

/* What the host decides and the joiner takes (range-checked on arrival). */
enum { NP_MODE_BATTLING, NP_MODE_VERSUS, NP_MODE_PARTY, NP_MODE_ROSTER, NP_MODE_MINIGAME };
#define NP_TABLES 253 /* versus: the battle debug selector's tables 0..252, 16 configs each */
#define NP_MINIGAMES 16 /* a minigame: which (the program's list is shorter and checks its own), and its terms'
                         * bits 0..6: the opponent, the second side the port's to play (bit 4), and a side the
                         * port's COM's (bits 5 and 6; include/pc_minigame.h); each side's character in the
                         * party's first two places (the host's, then the joiner's from its HELLO, or the host's
                         * choice where the COM plays the second side; 0..10, 255 none named) */
#define NP_MINIGAME_TERMS 0x7F
#define NP_MINIGAME_TWO_PLAYERS 0x10
#define NP_MINIGAME_COM2 0x40
/* the joiner plays the second side (else a COM does, the minigame's own or the port's, and the joiner watches) */
#define NP_MINIGAME_JOINER_PLAYS(config) (((config) & (NP_MINIGAME_TWO_PLAYERS | NP_MINIGAME_COM2)) == NP_MINIGAME_TWO_PLAYERS)
#define NP_MINIGAME_LOOKS 16 /* a side's character: the eleven, then the card table's own five (the program checks
                              * them against the minigame) */
/* What a joiner asks for (its HELLO): any match but a minigame, Gear Battling only, a minigame only. */
enum { NP_WANT_ANY, NP_WANT_BATTLING, NP_WANT_MINIGAME };

typedef struct {
    int delay;    /* input delay in vblanks, 1..15 */
    int progress; /* the story progress the Gear list follows, 0..1000 */
    int mode;     /* NP_MODE_*: Battling's PLAYER1 VS PLAYER2, a versus battle, party vs party, an approved
                   * enemy loadout (roster), or a minigame for two players */
    int table, config; /* versus and roster: the formation (table 0..252, config 0..15; roster: netplay.c
                        * sets table 2, config 13); a minigame: which, and its terms */
    int party[3];      /* versus and roster: the party's character ids (0..10, 255 none; the first one
                        * someone; roster: netplay.c sets the approved party); a minigame: the first
                        * side's character, then the second's (255: none named) */
    int pick;          /* host, versus: the formation is player 2's choice (its HELLO's); not sent */
    /* the settings that change the game (netplay.c's list, the same build on
     * both sides): the host's values, each within settingsLo..Hi */
    uint16_t settings[NP_SETTINGS_MAX];
} NpTerms;

/* Why a session ended (NpSession.reason). */
enum {
    NP_END_NONE,
    NP_END_ERROR,          /* the socket (why says) */
    NP_END_NOBODY,         /* host: nobody joined in time */
    NP_END_NO_ANSWER,      /* joiner sent a HELLO without a complete answer (address, port, firewall, code),
                            * or had only IPv6 addresses on a system without IPv6 (at once) */
    NP_END_REFUSED_BUILD,  /* joiner: the host runs another game (another compatibility id) */
    NP_END_REFUSED_REGION, /* ... another region */
    NP_END_BUSY,           /* ... the host is busy */
    NP_END_PICK,           /* ... the host lets player 2 choose the formation, and none came */
    NP_END_DESYNC,         /* the state hashes differ (at endFrame) */
    NP_END_DISC,           /* another disc */
    NP_END_LEFT,           /* the other player left (BYE) */
    NP_END_SILENT,         /* the other player went silent (NpSession.silentNs) */
    NP_END_NO_PARTY,       /* joiner: the host plays party vs party, and this side brought no party */
    NP_END_PARTY_REFUSED,  /* the other side refused this side's party (partyReason, partyMember) */
    NP_END_PEER_PARTY,     /* joiner: this side refused the host's party (partyReason, partyMember) */
    NP_END_REFUSED_MODE,   /* joiner: the host chose a mode other than the one asked for (Gear Battling, a
                            * minigame), or plays a minigame and this side asked for none */
    NP_END_SEND_FAILED,    /* the joiner's system accepted no HELLO for any address by the deadline */
};

/* What happens, for the program's messages (NpSession.note). */
enum {
    NP_NOTE_REFUSED,   /* host: a joiner did not meet the session's terms (text: the address) */
    NP_NOTE_WAITING,   /* a vblank waited a second for the other side */
    NP_NOTE_PAUSED,    /* the other side paused (its menu, the background) */
    NP_NOTE_BACK,      /* ... and goes on */
    NP_NOTE_LOST,      /* nothing heard for NP_LOST_NS: the connection is lost, the session waits */
    NP_NOTE_RESUMED,   /* ... and it is back: the lockstep goes on where it stopped */
    NP_NOTE_MOVED,     /* the other side's address changed (text: the new one) */
    NP_NOTE_REFUSED_PARTY, /* host: a player whose party failed the check (text: the address; partyReason,
                            * partyMember): the host waits on */
    NP_NOTE_COUNT
};

/* A party record coming in PARTY pages: the one HELLO (host) or WELCOME
 * (joiner) announced, by the joiner's nonce, its hash and its length; pages
 * of anything else are left out, so two records never mix. */
typedef struct {
    uint64_t nonce, hash;
    int bytes; /* 0: none announced */
    int pages, got;
    uint8_t have[NP_PARTY_PAGES];
    uint8_t data[NP_PARTY_MAX];
} NpAssembly;

enum { NP_RECORD_PENDING = -1 }; /* a custom roster awaits the local player's approval */

typedef struct NpSession NpSession;
struct NpSession {
    int host;
    int region; /* 'U' or 'J' */
    uint64_t k0, k1;
    uint64_t compatId; /* which builds play together (netplay.c: tools/netplay_compat.py's id) */
    uint64_t nonce;
    int hasPick, pickTable, pickConfig; /* joiner: its choice of formation, in its HELLO */
    int battlingOnly; /* joiner: connect only to a Gear Battling session */
    int minigameOnly; /* joiner: connect only to a minigame session (without it, never to one) */
    int minigameAs;   /* joiner: this side's character in a minigame, its id plus one (0: none named), in its HELLO */
    NetSocket* s;
    NetAddr peer;
    NpTerms terms;
    int settingsCount; /* the list's length, and each one's range (both sides) */
    uint16_t settingsLo[NP_SETTINGS_MAX], settingsHi[NP_SETTINGS_MAX];
    uint8_t welcome[NP_PACKET]; /* host: the answer, sent again to a repeated HELLO */
    uint8_t pages[NP_SETTINGS_PAGES + NP_PARTY_PAGES][NP_PACKET]; /* ... its settings, then its party */
    int pageCount;
    /* party vs party (NP_MODE_PARTY): this side's party record (npSetParty;
     * 0 bytes: none), and the other side's once connected; the check every
     * record from the other side passes before it is taken (the program's:
     * 0 when it may be used, else a reason 1..255 and the member's place,
     * 0-2 or -1, in *member). The host's answer carries what npSetParty was
     * given last: its check may still set it, knowing the joiner's */
    uint8_t party[NP_PARTY_MAX];
    int partyBytes;
    uint64_t partyHash;
    uint8_t peerParty[NP_PARTY_MAX];
    int peerPartyBytes;
    uint64_t peerPartyHash;
    int (*partyCheck)(NpSession* s, const uint8_t* record, int bytes, int* member);
    int partyReason, partyMember; /* NP_END_PARTY_REFUSED, NP_END_PEER_PARTY, NP_NOTE_REFUSED_PARTY: why (the
                                   * check's reason) and the member's place (0-2, -1 none) */
    /* lockstep */
    int started;
    uint32_t base;
    uint16_t mine[NP_RING], theirs[NP_RING];
    uint32_t mineTag[NP_RING], theirsTag[NP_RING];
    uint64_t myHash[NP_RING], peerHash[NP_RING];
    uint32_t myHashTag[NP_RING], peerHashTag[NP_RING];
    uint64_t discHash; /* 0: not checked */
    int discChecked;
    uint64_t lastSend, lastHeard;
    uint64_t token;      /* the session's (the joiner's nonce): the other side at a new address */
    uint32_t haveThrough; /* the other side's inputs: all of them up to this frame */
    uint32_t peerNeed;    /* the first of this side's inputs the other side lacks */
    int lost;
    uint32_t sentNewest, sentHashFrame; /* the last INPUT, again from a pause */
    uint64_t sentHash;
    int peerPaused;
    int idleCalls;
    uint64_t silentNs; /* the other side's silence that ends the session (NP_SILENT_NS) */
    uint64_t lostNs;   /* ... that counts as a lost connection (NP_LOST_NS) */
    /* the end */
    int over;
    int reason;        /* NP_END_* */
    uint32_t endFrame; /* NP_END_DESYNC: the vblank */
    int peerEnd;       /* NP_END_LEFT: the end the other side's BYE gave (the program's code; 0 none) */
    char why[200];
    /* the program's */
    void (*note)(NpSession* s, int what, const char* text);
    void (*poll)(void); /* while a vblank waits (the window can close) */
    int (*cancel)(void); /* the pre-match lobby can close from the menu */
    int reviewRoster; /* this host accepts an approved proposal from the joiner */
    void* user;
    /* tests: every testDrop-th datagram this side sends is lost (0: none);
     * none goes out until testBlackoutUntil (npTestBlackout) */
    unsigned testDrop, testSent;
    uint64_t testBlackoutUntil;
    /* tests, party vs party: this side's PARTY pages sent last to first and
     * each twice (testPartyShuffle); a decoy record's pages (another hash, the
     * same nonce) sent between them (testDecoy, testDecoyBytes) */
    int testPartyShuffle;
    const uint8_t* testDecoy;
    int testDecoyBytes;
};

/* SipHash-2-4 (the packets' tag). */
uint64_t npSipHash(uint64_t k0, uint64_t k1, const uint8_t* m, size_t n);
/* FNV-1a 64 (the state and disc hashes, the key from the code). */
#define NP_FNV0 14695981039346656037ull
uint64_t npFnv(uint64_t h, const void* p, size_t n);

/* A session's start: its side, the code both players type, this build's
 * compatibility id and region. Then npOpen (the socket: the host's port, 0 for any). */
void npInit(NpSession* s, int host, const char* code, uint64_t compatId, int region);
int npOpen(NpSession* s, int port);
void npClose(NpSession* s);

/* Packets: the header and tag put on, and checked (size, magic, version,
 * kind, tag). npSealVersion: in another protocol version (an older peer's
 * answer). npOlder: the version (NP_VERSION_OLDEST..NP_VERSION - 1) of a
 * packet of an older build with this code, of that kind, else 0. */
void npSeal(const NpSession* s, uint8_t* p, int kind);
void npSealVersion(const NpSession* s, uint8_t* p, int kind, int version);
int npValid(const NpSession* s, const uint8_t* p, int size);
int npOlder(const NpSession* s, const uint8_t* p, int size, int kind);
/* WELCOME's terms in and out; npGetTerms returns 0 when one is out of range. */
void npPutTerms(uint8_t* p, const NpTerms* t);
int npGetTerms(const uint8_t* p, NpTerms* t);

#if defined(PLATFORM_PC) && defined(XG_DIALOGUE_TERMS_TEST)
/* The game's settings collection and application, without a live session. */
void npTestCollectSettings(NpSession* s);
void npTestApplySettings(const NpTerms* terms);
#endif
#if defined(PLATFORM_PC) && defined(XG_NETPLAY_PARTY_TEST)
#include "card/heroes.h"
/* The game's party checks and an end's status line (netplay.c), without a
 * live session. npTestSetCodes: the names' code table (XG_PARTY_CODE_TABLE
 * bytes), NULL for none. npTestCheckParty: checkParty, and the members it
 * noted. npTestCheckFollowing: checkPartyAndFollow with `heroes`, and this
 * side's party after it. npTestStatusEnd: statusEnd's line for s->reason with the session as
 * *with, to netplayMenuStatus (the test's own). */
typedef struct {
    int roster, synchronized, battlingOnly, minigameOnly;
    uint8_t ownIds[3]; /* this side's party */
    int checkedIds[3]; /* the members of the record checked last */
} NpTestEnd;
void npTestSetCodes(const uint8_t* codes);
int npTestCheckParty(NpSession* s, const uint8_t* record, int bytes, int* member, int checkedIds[3]);
int npTestCheckFollowing(NpSession* s, const XgHeroLoadout* heroes, const uint8_t* record, int bytes, int* member,
                         XgPartyRecord* mine);
int npTestCheckRosterAgreement(NpSession* s, const uint8_t* data, int bytes, int* member);
void npTestStatusEnd(const NpSession* s, const NpTestEnd* with);
#endif
/* The settings' pages: how many, one put into a SETTINGS packet (after
 * `nonce`), and one taken (0: another list's length, or a value out of its
 * range; the values land in t->settings). */
int npPages(const NpSession* s);
void npPutSettings(const NpSession* s, uint8_t* p, int page, uint64_t nonce);
int npGetSettings(const NpSession* s, const uint8_t* p, NpTerms* t, int* page);
/* Party vs party: this side's record (1..NP_PARTY_MAX bytes; 0: none). Its
 * pages: how many for `bytes`, one put into a PARTY packet (after `nonce`,
 * the joiner's), and one taken into an assembly (1: it was the announced
 * record's; *done 1 once every page is in and the bytes hash to the
 * announced hash: then a->data is the record). npAssemblyStart announces
 * one (the same again keeps the pages in). */
uint64_t npPartyHash(const uint8_t* record, int bytes);
int npSetParty(NpSession* s, const uint8_t* record, int bytes);
int npPartyPages(int bytes);
void npPutParty(uint8_t* p, uint64_t nonce, const uint8_t* record, int bytes, uint64_t hash, int page);
void npAssemblyStart(NpAssembly* a, uint64_t nonce, uint64_t hash, int bytes);
int npAssemblyTake(NpAssembly* a, const uint8_t* p, int* done);

/* The handshake. Host: the first player with the right code, build and
 * region (and in party vs party a party that passes s->partyCheck), within
 * `waitNs` (refused ones get their answer and are noted); the terms are
 * s->terms. Joiner: npJoin for one address, npJoinAny for the resolver's
 * list (1..NET_ADDR_MAX). One nonce and one wait for the whole list. Each
 * HELLO and its party pages go to the next address in turn, skipping IPv6
 * on an IPv4 socket.
 * From the first WELCOME or SETTINGS with this nonce, even from an address
 * not called, try only that address (s->peer) until the whole answer is in.
 * The terms land in s->terms. The host's party must pass s->partyCheck:
 * else the host is told, and the session ends. Either side's party lands
 * in the other's peerParty. An older build's HELLO gets
 * "another build" in its own version, and the joiner's HELLO goes out in the
 * older versions too (marked as a newer build's, so a new host leaves them),
 * so an older host answers the same. 1 when connected; 0 with s->why. */
int npHost(NpSession* s, uint64_t waitNs);
int npJoin(NpSession* s, const NetAddr* host, uint64_t waitNs);
int npJoinAny(NpSession* s, const NetAddr* hosts, int count, uint64_t waitNs);

/* Lockstep, once per vblank n (counting on from any start, one by one):
 * `local` is this side's input now, `hash` the state's hash at n. Out come
 * the two pads for n (player 1 the host's): the inputs each side gave `delay`
 * vblanks before, 0 for the first `delay`. Waits for the other side's;
 * 0 when the session ended. */
int npFrame(NpSession* s, uint32_t n, unsigned local, uint64_t hash, unsigned* port1, unsigned* port2);
/* The event pump, also from a pause's loop: the other side heard, and this
 * one kept alive (its last input again, marked paused) while no vblank comes. */
void npIdle(NpSession* s);
/* The other side told this one leaves; `end` (0..255, the program's code, 0
 * none) is why, when the session ended of itself (the game's end, which the
 * other side reaches a few vblanks later): it says the same then. */
void npBye(NpSession* s, int end);
/* The other side's silence after which the connection counts as lost (the
 * session waits for it), and after which the session ends. */
#define NP_LOST_NS 3000000000ull
#define NP_SILENT_NS 60000000000ull

/* Tests: nothing this side sends goes out for `ns` from now (an outage); a
 * new socket on another port in place of this side's (an address change);
 * the other side heard and this side's last INPUT sent again, not as a pause
 * (a side done with its vblanks answering the other's last ones). */
void npTestBlackout(NpSession* s, uint64_t ns);
int npTestMove(NpSession* s);
void npTestResend(NpSession* s);

#ifdef __cplusplus
}
#endif

#endif /* PORT_SYSTEM_NETPLAY_CORE_H */
