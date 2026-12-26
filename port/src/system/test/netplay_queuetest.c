/* Netplay's input queue (system/netplay_core.c): which of this side's inputs each vblank's INPUTs carry when the
 * other side's confirmations are a long way behind, and which of the other side's inputs are taken. The host at
 * delay 15, from vblank 0:
 *
 *   a  no INPUT from the other side: at each of vblanks 0-14 the first INPUT starts at the first input the other
 *      side lacks, and the newest input goes out at its own vblank; one INPUT while eight hold them all, then a
 *      second with the last eight, the same as the first but for its inputs (also the two a pause sends)
 *   b  a peer 6 vblanks away each way: over 600 vblanks it holds the input of vblank n by vblank n + 6
 *   c  the same with four vblanks' packets lost, then with twelve (more than an INPUT holds): it still gets every
 *      input, those lost with the first vblank after the loss
 *   d  a peer 1 vblank away: one INPUT a vblank, from the first input it lacks
 *
 * The host at delay 6, both pads checked at every vblank:
 *
 *   e  the peer's INPUT with inputs 6-13 comes a second time at vblank 258, when the inputs through 264 are held and
 *      those of 262-264 have the ring places of 6-8: play goes on through vblank 300
 *   f  an INPUT of the peer's 256 frames ahead of inputs still to be played, with other values: neither those nor,
 *      256 vblanks later, the inputs of its own frames are changed
 *   g  the peer's inputs two at a time, the later two first, each INPUT twice: the later two are kept, and an INPUT
 *      with only the missing two closes the gap; from vblank 0, over frame 2^31, and with the inputs' frames going
 *      on from 2^32 - 1 to 0
 *
 * A joiner (npJoin) and a scripted host 10 ms away, which answers a HELLO of this version with its WELCOME and its
 * settings:
 *
 *   h  an IPv4 socket and a host at an IPv6 address: the join ends at once, saying so, with nothing sent
 *   i  the same socket and a host at an IPv4 address: it joins
 *   j  a socket with both and a host at an IPv6 address: it joins
 *   k  a socket with both and a host at an IPv4 address, every datagram of the first HELLO refused by netSend: the
 *      HELLO is sent again at the first turn of npJoin's loop more than 250 ms later, not before, and it joins
 *
 * The timers of a wait: the host at delay 6 has the peer's first input alone, so vblank 7 waits, in steps of 2 ms; the
 * session's INPUTs are lost. Lost is set to 1.2 s without a packet and silent to 1.6 s, each limit counted from the
 * peer's last INPUT and passed only at the first step beyond it:
 *
 *   l  the INPUT goes out at 0, 18 and 36 ms, at no other time before the missing input comes at 53 ms
 *   m  the waiting note comes once, 1002 ms after the last INPUT
 *   n  the lost note comes once, 1202 ms after it; the missing input gives the resumed note once and ends the wait
 *   o  the session ends as silent 1602 ms after it, its INPUT sent every 18 ms until then; and again with an INPUT
 *      without the missing input 2 ms before the limit: 1602 ms after that one
 *   p  npIdle: nothing before the first npFrame, at its first call after a vblank or within 100 ms of the last INPUT;
 *      then one INPUT marked paused, and the next vblank's is not
 *   q  the peer paused, its INPUT coming every 100 ms for 1.5 s: one paused note, one back note at its end, no other
 *
 * Another player, another region, another disc, another port. In s, t and v the host's answer is made by the host's
 * own code:
 *
 *   r  a HELLO from another address during a session, the only datagram since the peer's last INPUT: a host answers
 *      that address, and no other, that it is busy, with the HELLO's nonce; a joiner answers nothing. The session keeps
 *      its peer and the time it last heard it, and plays the next vblank
 *   s  a joiner given that answer: the join ends as busy
 *   t  npHost of region U refuses a HELLO of region J, right in all else, with one refused note, and in the same call
 *      takes a player of region U at another address; the joiner of region J, given the refusal, ends as refused for
 *      its region
 *   u  the peer's first INPUT, at vblank 1, has another disc's hash: the session ends there, saying so; with the same
 *      hash, or with none on this side, it plays on
 *   v  the second SETTINGS page lost, the joiner's next HELLO comes from another port: the same WELCOME and both
 *      pages go there, the joiner takes the host's terms, and both play on at the new port with the right pads, even
 *      after a late HELLO from the old one
 *
 * A name with two addresses, one IPv6 and one IPv4:
 *
 *   w  the first takes datagrams but never answers, in either order: the next HELLO goes to the second. Its second
 *      SETTINGS page lost, the HELLO goes there again, every HELLO of every version with the one nonce
 *   x  neither answers. The system refuses sends to zero, one or both addresses. Both are tried until the
 *      deadline. Any version of the HELLO counts, even when lost on the way. A party page alone does not
 *   y  IPv6 first, on an IPv4 socket or with its sends refused: the joiner reaches the IPv4 address
 *   z  both reach one host, party vs party, the host's own code answering. Its first answer to get through is a
 *      SETTINGS page over IPv4, then a late WELCOME over IPv6: the HELLO and party go again over IPv4. The host
 *      keeps its IPv6 peer until the first INPUT, then both play over IPv4 with the right pads
 *
 * In a-d every INPUT is compared whole with one laid out here by the offsets in netplay_core.c's header comment. An
 * input's value follows from its frame, so a wrong or a missing one shows.
 *
 * netplay_core.c is included whole. The socket (net.h) is two queues of this file's, and the clock moves only
 * where the test moves it: no network, no waiting. */
#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define START_NS 1000000000ull /* the clock at vblank 0 */
#define VBLANK_NS (1000000000ull / 60)

/* The session's clock: only clockTo moves it. */
static uint64_t clockNs;
static uint64_t testTicks(void) { return clockNs; }
#define SDL_GetTicksNS() testTicks()

#include "../netplay_core.c"

static int checks;
static const char* running = ""; /* the case a failed check is in ... */
static uint32_t at;              /* ... and the vblank */
#define CHECK_CONTEXT fprintf(stderr, "%s, vblank %u: ", running, at)
#include "test/check.h"

#define FRAMES 600
#define DELAY 15
#define INPUTS (FRAMES + DELAY) /* the frames the session has an input for: DELAY.. */
#define LOSS_AT 100             /* c: the first vblank whose packets are lost */
#define SHORT_DELAY 6           /* e-g */
#define LATE_AT 258             /* e: the vblank the old INPUT comes again at */
#define AHEAD_AT 100            /* f: the vblank the INPUT from far ahead comes at */
#define GAP_VBLANKS 64          /* g: a run's length */
#define JOIN_WIRE_NS 10000000ull    /* h-k: a datagram's way, each way */
#define JOIN_WAIT_NS 60000000000ull /* ... npJoin's limit */
#define HELLO_AGAIN_NS 250000000ull /* ... a HELLO without an answer is sent again after more than this */
#define SETTINGS (NP_PAGE + 3)      /* ... the host's settings: two pages */
#define HELLOS (NP_VERSION - NP_VERSION_OLDEST + 1) /* ... the datagrams of one HELLO: one a version */
#define MS_NS 1000000ull
#define JOIN_RETRY_NS (HELLO_AGAIN_NS + 50 * MS_NS) /* x: the first 50 ms step past the interval */
#define JOIN_BURSTS (1 + (int)(JOIN_WAIT_NS / JOIN_RETRY_NS))
#define WAIT_AT (SHORT_DELAY + 1)        /* l-o, q: the vblank that waits */
#define STEP_NS (2 * MS_NS)              /* ... npFrame's netWait */
#define AGAIN_NS (18 * MS_NS)            /* ... from one INPUT to the next: the first step past 16 ms */
#define HEARD_NS (100 * MS_NS)           /* m-o: the peer's INPUT the limits count from, after vblank WAIT_AT */
#define WAITING_LIMIT_NS (1000 * MS_NS)  /* ... the waiting note's limit */
#define LOST_LIMIT_NS (1200 * MS_NS)     /* ... the session's lostNs */
#define SILENT_LIMIT_NS (1600 * MS_NS)   /* ... and silentNs: twice over, within MAX_WAITS */
#define PAUSE_LIMIT_NS (100 * MS_NS)     /* p: npIdle sends when the last INPUT is older than this */
#define NEXT_AT (SHORT_DELAY + 1)        /* r: the first vblank after the HELLO */
#define DISC 0x1122334455667788ull
#define OTHER_DISC (DISC ^ (1ull << 63)) /* u: another in one bit alone */
#define TOKEN 0x99AABBCCDDEEFF01ull
#define NONCE 0x0F1E2D3C4B5A6978ull /* r-t: the nonce of the player at otherAddr */

static NpSession S; /* the session under test */
static int faults;  /* what no case may see: a full queue, a datagram that is no INPUT, an input with two values */

/* A side's input for frame f (never 0, what a missing one is sent as). */
static uint16_t inputFor(int host, uint32_t f) { return (uint16_t)(host ? f * 37u + 1u : f * 101u + 5u); }

/* The state's hash at a vblank, the same on both sides. */
static uint64_t hashOf(uint32_t n) { return (uint64_t)n * 0x9E3779B97F4A7C15ull + 1; }

/* A little-endian number of `bytes` bytes at p, in and out. */
static void lay(uint8_t* p, int bytes, uint64_t v) {
    for (int i = 0; i < bytes; i++) p[i] = (uint8_t)(v >> (8 * i));
}
static uint64_t number(const uint8_t* p, int bytes) {
    uint64_t v = 0;
    for (int i = 0; i < bytes; i++) v |= (uint64_t)p[i] << (8 * i);
    return v;
}

/* A side's INPUT as the protocol has it: `count` inputs from frame `first`, `need` the first of the other side's
 * it lacks, vblank n's hash. */
static void layInput(uint8_t* p, int host, uint32_t first, int count, int paused, uint32_t need, uint32_t n) {
    memset(p, 0, NP_PACKET);
    memcpy(p, "XGNP", 4);
    p[4] = NP_VERSION;
    p[5] = NP_INPUT;
    lay(p + 8, 4, first);
    p[12] = (uint8_t)count;
    p[13] = (uint8_t)paused;
    lay(p + 16, 4, need);
    lay(p + 20, 4, n);
    lay(p + 24, 8, hashOf(n));
    lay(p + 32, 8, DISC);
    for (int k = 0; k < count; k++) lay(p + 40 + 2 * k, 2, inputFor(host, first + (uint32_t)k));
    lay(p + 56, 8, TOKEN);
    lay(p + 72, 8, npSipHash(S.k0, S.k1, p, 72));
}

/* ---- the queues: datagrams under way ---- */

#define QUEUE 256

typedef struct {
    uint64_t due; /* the clock it arrives at */
    NetAddr addr; /* where it goes (outgoing) or comes from (incoming) */
    int size;
    uint8_t data[NP_PACKET];
} Datagram;

typedef struct {
    Datagram d[QUEUE];
    int head, count;
} Queue;

static Queue outgoing, incoming; /* from the session, and to it */
static uint64_t wireNs;          /* a datagram's way, each way */
static int losing;               /* what the session sends now is lost */

/* What the session sent since sentCount was last set to 0, lost or not (the first few kept). */
static Datagram sent[4 * HELLOS]; /* w, x: the first HELLOs in every version */
static uint64_t sentNs[256]; /* ... and the clock at each (more of them kept) */
static int sentCount;

static int haveV6;              /* the sockets netOpen gives have IPv6 too, else IPv4 alone */
static int refusing;            /* how many of the next netSend calls fail */
static const NetAddr* refuseAt; /* every send to this address fails */
static int calls;               /* the netSend calls of the case, those that failed too */
static uint64_t callNs[JOIN_BURSTS * HELLOS];
static NetAddr callAddr[JOIN_BURSTS * HELLOS];

static void put(Queue* q, const NetAddr* addr, const void* data, int size) {
    if (q->count == QUEUE || size > NP_PACKET) {
        faults++;
        return;
    }
    Datagram* d = &q->d[(q->head + q->count++) % QUEUE];
    d->due = clockNs + wireNs;
    d->addr = *addr;
    d->size = size;
    memcpy(d->data, data, (size_t)size);
}

static int arrived(const Queue* q) { return q->count > 0 && q->d[q->head].due <= clockNs; }

/* The next datagram that has arrived, NULL when there is none. */
static const Datagram* take(Queue* q) {
    if (!arrived(q)) return NULL;
    const Datagram* d = &q->d[q->head];
    q->head = (q->head + 1) % QUEUE;
    q->count--;
    return d;
}

/* ---- the other player, scripted: at each of its vblanks it takes what has arrived, says what it lacks, and gives
 * its own last eight inputs. It never waits for the session. In lockstep (e, f) it gives its inputs from the first
 * one the session asked for last, the last eight only when it has none of those; and a vblank whose input of the
 * session's it lacks it does not leave: it says the same again. ---- */

static const NetAddr peerAddr = {{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 192, 0, 2, 1}, 7461};

static struct {
    int on;
    int lockstep;
    uint32_t vblank;       /* its next */
    uint32_t stood;        /* in lockstep: how many vblanks it has stood still, waiting */
    uint32_t asked;        /* the first of its inputs the session lacks, as the session said last */
    uint32_t need;         /* the first of the session's inputs it lacks */
    uint32_t said[FRAMES]; /* ... as its INPUT of each vblank said */
    uint16_t got[INPUTS];  /* the session's inputs by frame ... */
    int gotAt[INPUTS];     /* ... and the vblank each first came at (-1: not yet) */
} peer;

static void peerTake(const Datagram* d) {
    if (!npValid(&S, d->data, d->size) || d->data[5] != NP_INPUT || !netAddrEqual(&d->addr, &peerAddr)) {
        faults++;
        return;
    }
    uint32_t first = (uint32_t)number(d->data + 8, 4);
    peer.asked = (uint32_t)number(d->data + 16, 4);
    for (int k = 0; k < d->data[12]; k++) {
        uint32_t f = first + (uint32_t)k;
        uint16_t v = (uint16_t)number(d->data + 40 + 2 * k, 2);
        if (f >= INPUTS || (peer.gotAt[f] >= 0 && peer.got[f] != v)) {
            faults++;
        } else if (peer.gotAt[f] < 0) {
            peer.got[f] = v;
            peer.gotAt[f] = (int)peer.vblank;
        }
    }
}

static void peerVblank(void) {
    uint8_t p[NP_PACKET];
    const Datagram* d;
    uint32_t k = peer.vblank - peer.stood;
    while ((d = take(&outgoing)) != NULL) peerTake(d);
    while (peer.need < INPUTS && peer.gotAt[peer.need] >= 0) peer.need++;
    if (peer.vblank < FRAMES) peer.said[peer.vblank] = peer.need;
    if (peer.lockstep && peer.need < k) { /* the vblank before still lacks its input */
        peer.stood++;
        k--;
    }
    uint32_t newest = k + (uint32_t)S.terms.delay;
    int count = k + 1 < NP_INPUTS ? (int)k + 1 : NP_INPUTS;
    uint32_t first = newest - (uint32_t)(count - 1);
    if (peer.lockstep && peer.asked <= newest) {
        first = peer.asked;
        count = newest - first < NP_INPUTS ? (int)(newest - first) + 1 : NP_INPUTS;
    }
    layInput(p, 0, first, count, 0, peer.need, k);
    put(&incoming, &peerAddr, p, NP_PACKET);
    peer.vblank++;
}

static void peerStart(int lockstep) {
    memset(&peer, 0, sizeof peer);
    memset(peer.gotAt, 0xFF, sizeof peer.gotAt);
    peer.asked = peer.need = (uint32_t)S.terms.delay;
    peer.lockstep = lockstep;
    peer.on = 1;
}

/* ---- the host a joiner asks (h-k, w, y), scripted: it answers a HELLO of this version from the address the HELLO
 * went to, unless silent there. ---- */

static NpSession H;   /* the host's side: its key, terms and settings */
static int hostThere; /* it answers */
static const NetAddr* silentAt;
static int loseSettings; /* lose the second page of the next answer */

static void hostAnswers(void) {
    const Datagram* d;
    while ((d = take(&outgoing)) != NULL) {
        uint8_t p[NP_PACKET] = {0};
        if (npOlder(&H, d->data, d->size, NP_HELLO)) continue; /* for an older host */
        if (!npValid(&H, d->data, d->size) || d->data[5] != NP_HELLO) {
            faults++;
            continue;
        }
        if (silentAt != NULL && netAddrEqual(&d->addr, silentAt)) continue;
        uint64_t nonce = number(d->data + 16, 8);
        lay(p + 8, 8, H.compatId);
        lay(p + 16, 8, nonce);
        npPutTerms(p, &H.terms);
        npSeal(&H, p, NP_WELCOME); /* its byte 25 is 0: not refused */
        put(&incoming, &d->addr, p, NP_PACKET);
        for (int page = 0; page < npPages(&H); page++) {
            if (loseSettings && page == 1) {
                loseSettings = 0;
                continue;
            }
            npPutSettings(&H, p, page, nonce);
            npSeal(&H, p, NP_SETTINGS);
            put(&incoming, &d->addr, p, NP_PACKET);
        }
    }
}

/* ---- the clock ---- */

static uint64_t vblankNs(uint32_t n) { return START_NS + n * VBLANK_NS; }

/* The clock on to t, the peer's vblanks on the way there each at its time; the host answers at t. */
static void clockTo(uint64_t t) {
    while (peer.on && vblankNs(peer.vblank) <= t) {
        clockNs = vblankNs(peer.vblank);
        peerVblank();
    }
    if (t > clockNs) clockNs = t;
    if (hostThere) hostAnswers();
}

/* ---- net.h, as far as netplay_core.c calls it ---- */

#define MAX_WAITS 2000 /* netWait calls after which a run is given up */

struct NetSocket {
    int open;
    int v6;
};
static NetSocket theSocket;
static int waits;

int netInit(void) { return 1; }
void netQuit(void) {}
const char* netError(void) { return "no network in the test"; }
NetSocket* netOpen(int port) {
    (void)port;
    theSocket.open = 1;
    theSocket.v6 = haveV6;
    return &theSocket;
}
void netClose(NetSocket* s) { s->open = 0; }
int netSocketV6(const NetSocket* s) { return s->v6; }

/* The addresses ::ffff:0:0/96 are IPv4's. */
int netAddrIsV4(const NetAddr* a) {
    static const uint8_t prefix[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF};
    return memcmp(a->ip, prefix, sizeof prefix) == 0;
}

int netSend(NetSocket* s, const NetAddr* to, const void* data, int size) {
    if (!s->open || size > NP_PACKET) {
        faults++;
        return 0;
    }
    if (calls < (int)SDL_arraysize(callNs)) {
        callNs[calls] = clockNs;
        callAddr[calls] = *to;
    }
    calls++;
    if (refusing > 0) {
        refusing--;
        return 0;
    }
    if (refuseAt != NULL && netAddrEqual(to, refuseAt)) return 0;
    if (!s->v6 && !netAddrIsV4(to)) return 0; /* an IPv4 socket never sends there */
    if (sentCount < (int)SDL_arraysize(sent)) {
        sent[sentCount].addr = *to;
        sent[sentCount].size = size;
        memcpy(sent[sentCount].data, data, (size_t)size);
    }
    if (sentCount < (int)SDL_arraysize(sentNs)) sentNs[sentCount] = clockNs;
    sentCount++;
    if (!losing) put(&outgoing, to, data, size);
    return 1;
}

int netRecv(NetSocket* s, NetAddr* from, void* data, int cap) {
    const Datagram* d = s->open ? take(&incoming) : NULL;
    if (d == NULL) return -1;
    int size = d->size < cap ? d->size : cap;
    *from = d->addr;
    memcpy(data, d->data, (size_t)size);
    return size;
}

int netWait(NetSocket* s, int ms) {
    (void)s;
    waits++;
    for (; ms > 0 && !arrived(&incoming); ms--) clockTo(clockNs + 1000000);
    return arrived(&incoming);
}

int netAddrEqual(const NetAddr* a, const NetAddr* b) {
    return a->port == b->port && memcmp(a->ip, b->ip, sizeof a->ip) == 0;
}
void netAddrText(const NetAddr* a, char* out, int size) { snprintf(out, (size_t)size, "peer:%d", a->port); }

/* The session's cancel hook: a wait that nothing ends stops the run. */
static int waitedTooLong(void) { return waits > MAX_WAITS; }

/* The same for l-o and q: npFrame calls it at the start of every step, so turnNs ends as the clock at the last one. */
static uint64_t turnNs;
static int waitTurn(void) {
    turnNs = clockNs;
    return waitedTooLong();
}

/* The session's note hook (l-q): each note and the clock at it (the first few kept). */
static struct {
    int what;
    uint64_t ns;
} notes[8];
static int noteCount;

static void noted(NpSession* s, int what, const char* text) {
    (void)s;
    (void)text;
    if (noteCount < (int)SDL_arraysize(notes)) {
        notes[noteCount].what = what;
        notes[noteCount].ns = clockNs;
    }
    noteCount++;
}

static int noteIs(int i, int what, uint64_t ns) {
    return i < noteCount && notes[i].what == what && notes[i].ns == ns;
}

/* ---- the cases ---- */

/* Every case's start: the clock at vblank 0, the queues empty, a datagram `wire` ns under way, sockets with IPv6 and
 * IPv4, no other side there. */
static void reset(uint64_t wire) {
    clockNs = START_NS;
    memset(&outgoing, 0, sizeof outgoing);
    memset(&incoming, 0, sizeof incoming);
    memset(&peer, 0, sizeof peer);
    wireNs = wire;
    losing = sentCount = waits = faults = 0;
    hostThere = refusing = calls = 0;
    refuseAt = NULL;
    silentAt = NULL;
    loseSettings = 0;
    noteCount = 0;
    turnNs = 0;
    haveV6 = 1;
    at = 0;
}

/* The host connected at vblank 0 as npHost leaves it, at input delay `delay`, the queues empty, a datagram `away`
 * vblanks under way; the peer is not there until peerStart. */
static int start(uint32_t away, int delay) {
    reset(away * VBLANK_NS);
    npInit(&S, 1, "orange", 1, 'U');
    S.terms.delay = delay;
    S.discHash = DISC;
    S.token = TOKEN;
    S.peer = peerAddr;
    S.lastHeard = clockNs;
    S.cancel = waitedTooLong;
    CHECK(npOpen(&S, 0));
    return 0;
}

/* The session's vblank n at its time; what it sends is in sent[]. 1 when npFrame gave its pads. */
static int frame(uint32_t n, unsigned* port1, unsigned* port2) {
    at = n;
    clockTo(vblankNs(n));
    sentCount = 0;
    return npFrame(&S, n, inputFor(1, n + (uint32_t)S.terms.delay), hashOf(n), port1, port2);
}

/* Vblank n's pads: nothing for the first `delay` vblanks, then both sides' inputs of frame n. */
static int padsRight(uint32_t n, unsigned port1, unsigned port2) {
    int none = n - S.base < (uint32_t)S.terms.delay;
    return port1 == (none ? 0u : inputFor(1, n)) && port2 == (none ? 0u : inputFor(0, n));
}

/* The i-th datagram sent is this INPUT of the session's, byte for byte. */
static int sentIs(int i, uint32_t first, int count, int paused, uint32_t need, uint32_t n) {
    uint8_t p[NP_PACKET];
    layInput(p, 1, first, count, paused, need, n);
    return i < sentCount && sent[i].size == NP_PACKET && memcmp(sent[i].data, p, NP_PACKET) == 0 &&
           netAddrEqual(&sent[i].addr, &peerAddr);
}

/* One of the INPUTs sent has frame f's input, with its value. */
static int sentHas(uint32_t f) {
    for (int i = 0; i < sentCount && i < (int)SDL_arraysize(sent); i++) {
        uint32_t k = f - (uint32_t)number(sent[i].data + 8, 4);
        if (k < sent[i].data[12] && number(sent[i].data + 40 + 2 * k, 2) == inputFor(1, f)) return 1;
    }
    return 0;
}

/* The two INPUTs sent differ in their inputs alone: the same pause, need, hash frame, hash and disc (13..39) and
 * token (56..63). */
static int sentAlike(void) {
    return sentCount == 2 && memcmp(sent[0].data + 13, sent[1].data + 13, 40 - 13) == 0 &&
           memcmp(sent[0].data + 56, sent[1].data + 56, 8) == 0;
}

/* a */
static int noAnswer(void) {
    unsigned port1, port2;
    if (start(0, DELAY)) return 1;
    for (uint32_t n = 0; n < DELAY; n++) {
        CHECK(frame(n, &port1, &port2));
        CHECK(port1 == 0 && port2 == 0);
        CHECK(sentIs(0, DELAY, n < NP_INPUTS ? (int)n + 1 : NP_INPUTS, 0, DELAY, n));
        CHECK(sentHas(n + DELAY));
        if (n < NP_INPUTS) {
            CHECK(sentCount == 1);
        } else {
            CHECK(sentAlike());
            CHECK(sentIs(1, n + DELAY - 7, 8, 0, DELAY, n));
        }
    }
    /* a pause: the last vblank's INPUTs again, both marked paused */
    clockTo(clockNs + 200000000ull);
    sentCount = 0;
    npIdle(&S);
    npIdle(&S);
    CHECK(sentAlike());
    CHECK(sentIs(0, DELAY, 8, 1, DELAY, DELAY - 1) && sentIs(1, 2 * DELAY - 8, 8, 1, DELAY, DELAY - 1));
    CHECK(waits == 0 && faults == 0);
    npClose(&S);
    return 0;
}

static int mostSent; /* the most INPUTs play's session sent at one vblank */

/* FRAMES vblanks against the peer `away` vblanks away, the packets the session sends in `lost` of them from
 * LOSS_AT on lost; then the time the last ones need to arrive. At every vblank the first INPUT starts at the
 * peer's need, there is a second only when the first cannot hold them all, and the pads are both sides'. */
static int play(uint32_t away, uint32_t lost) {
    unsigned port1, port2;
    if (start(away, DELAY)) return 1;
    peerStart(0);
    mostSent = 0;
    for (uint32_t n = 0; n < FRAMES; n++) {
        losing = n >= LOSS_AT && n < LOSS_AT + lost;
        CHECK(frame(n, &port1, &port2));
        if (sentCount > mostSent) mostSent = sentCount;
        CHECK(port1 == (n < DELAY ? 0 : inputFor(1, n)) && port2 == (n < DELAY ? 0 : inputFor(0, n)));
        /* npFrame sends, then receives: what it knew is what arrived by the vblank before */
        uint32_t need = n > away ? peer.said[n - 1 - away] : DELAY;
        uint32_t lacks = n > away ? n - away + DELAY : DELAY; /* the first of the peer's inputs not there yet */
        uint32_t open = n + DELAY - need + 1;                 /* inputs not confirmed */
        CHECK(sentIs(0, need, open < 8 ? (int)open : 8, 0, lacks, n));
        CHECK(sentCount == 1 || (open > 8 && sentAlike() && sentIs(1, n + DELAY - 7, 8, 0, lacks, n)));
    }
    losing = 0;
    clockTo(vblankNs(FRAMES - 1 + away));
    CHECK(waits == 0 && faults == 0);
    npClose(&S);
    return 0;
}

/* The peer holds the input of every vblank n, with its value, by n + away; one lost by the first vblank after the
 * loss + away. */
static int held(uint32_t away, uint32_t lost) {
    for (uint32_t n = 0; n < FRAMES; n++) {
        uint32_t f = n + DELAY;
        uint32_t from = n >= LOSS_AT && n < LOSS_AT + lost ? LOSS_AT + lost : n;
        at = n;
        CHECK(peer.gotAt[f] >= 0 && peer.gotAt[f] <= (int)(from + away));
        CHECK(peer.got[f] == inputFor(1, f));
    }
    return 0;
}

/* d: one INPUT at every vblank (play has checked that it starts at the peer's need). */
static int nearPeer(void) {
    if (play(1, 0) || held(1, 0)) return 1;
    CHECK(mostSent == 1);
    return 0;
}

/* e. The peer is four vblanks away for its first eight, so that its INPUT of vblank 7 still starts at its first
 * input; then its INPUTs come at once, and the session holds every input the peer has given. */
static int lateInput(void) {
    unsigned port1, port2;
    Datagram late = {0};
    if (start(4, SHORT_DELAY)) return 1;
    peerStart(1);
    for (uint32_t n = 0; n <= 300; n++) {
        if (n == 8) wireNs = 0;
        CHECK(frame(n, &port1, &port2));
        CHECK(padsRight(n, port1, port2));
        if (n == 7) { /* the peer's last INPUT, still under way */
            late = incoming.d[(incoming.head + incoming.count - 1) % QUEUE];
            CHECK(number(late.data + 8, 4) == SHORT_DELAY && late.data[12] == NP_INPUTS);
        }
        if (n == LATE_AT) {
            CHECK(S.haveThrough == LATE_AT + SHORT_DELAY);
            put(&incoming, &late.addr, late.data, late.size);
        }
    }
    CHECK(waits == 0 && faults == 0);
    npClose(&S);
    return 0;
}

/* f. The INPUT from far ahead has this side's values for its frames, which are never the peer's. */
static int farAhead(void) {
    unsigned port1, port2;
    uint32_t first = AHEAD_AT + 1 + NP_RING;
    if (start(0, SHORT_DELAY)) return 1;
    peerStart(1);
    for (uint32_t n = 0; n <= first + 2 * NP_INPUTS; n++) {
        CHECK(frame(n, &port1, &port2));
        CHECK(padsRight(n, port1, port2));
        if (n == AHEAD_AT) {
            uint8_t p[NP_PACKET];
            CHECK(S.haveThrough == AHEAD_AT + SHORT_DELAY);
            for (uint32_t f = first; f < first + NP_INPUTS; f++) {
                CHECK(inputFor(1, f) != inputFor(0, f) && inputFor(1, f) != inputFor(0, f - NP_RING));
            }
            layInput(p, 1, first, NP_INPUTS, 0, peer.need, n);
            put(&incoming, &peerAddr, p, NP_PACKET);
        }
    }
    CHECK(waits == 0 && faults == 0);
    npClose(&S);
    return 0;
}

/* g, from vblank `base`. No scripted peer: of every four inputs the last two come at the peer's vblank of the
 * newest, the first two alone two vblanks later, one vblank before the first is played. */
static int gaps(uint32_t base) {
    unsigned port1, port2;
    if (start(0, SHORT_DELAY)) return 1;
    for (uint32_t k = 0; k < GAP_VBLANKS; k++) {
        uint32_t n = base + k;
        int later = k % 4 == 3, missing = k % 4 == 1 && k > 1;
        clockTo(vblankNs(n));
        if (later || missing) {
            uint8_t p[NP_PACKET];
            layInput(p, 0, later ? n + 5 : n + 1, 2, 0, n + SHORT_DELAY, n);
            put(&incoming, &peerAddr, p, NP_PACKET);
            put(&incoming, &peerAddr, p, NP_PACKET);
        }
        CHECK(frame(n, &port1, &port2));
        CHECK(padsRight(n, port1, port2));
        if (later) CHECK(S.haveThrough == n + 2);   /* up to the gap */
        if (missing) CHECK(S.haveThrough == n + 4); /* over it, to the two that came first */
    }
    CHECK(waits == 0 && faults == 0);
    npClose(&S);
    return 0;
}

static const NetAddr hostV6 = {{0x20, 0x01, 0x0D, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}, 7461}; /* 2001:db8::1 */

static uint64_t againNs; /* the first turn of npJoin's loop at which the HELLO is due again (0: not yet) */

/* The session's poll hook, which npJoin calls at every turn, before it sends. */
static void joinTurn(void) {
    if (againNs == 0 && clockNs - START_NS > HELLO_AGAIN_NS) againNs = clockNs;
}

/* A joiner before npJoin, its socket with IPv6 or without, and the host with settings of its own. */
static int startJoin(int v6) {
    reset(JOIN_WIRE_NS);
    haveV6 = v6;
    againNs = 0;
    npInit(&H, 1, "orange", 1, 'U');
    H.terms.delay = 5;
    H.terms.progress = 321;
    npInit(&S, 0, "orange", 1, 'U');
    S.cancel = waitedTooLong;
    S.poll = joinTurn;
    H.settingsCount = S.settingsCount = SETTINGS;
    for (int i = 0; i < SETTINGS; i++) {
        H.terms.settings[i] = (uint16_t)(1000 + 7 * i);
        S.settingsHi[i] = 2000;
    }
    hostThere = 1;
    CHECK(npOpen(&S, 0));
    return 0;
}

/* npJoin connected to the host at `host`, whose terms it has; one HELLO went out, in every version, at `sentNs`, and
 * the answer to it was all it waited for. */
static int joined(const NetAddr* host, uint64_t sentNs) {
    _Static_assert(HELLOS <= SDL_arraysize(sent), "sent[] keeps a whole HELLO");
    CHECK(!S.over && S.reason == NP_END_NONE);
    CHECK(netAddrEqual(&S.peer, host) && S.token == S.nonce);
    CHECK(S.terms.delay == H.terms.delay && S.terms.progress == H.terms.progress && S.terms.mode == H.terms.mode);
    CHECK(memcmp(S.terms.settings, H.terms.settings, sizeof S.terms.settings) == 0);
    CHECK(sentCount == HELLOS);
    for (int i = 0; i < HELLOS; i++) {
        CHECK(sent[i].size == NP_PACKET && netAddrEqual(&sent[i].addr, host));
        CHECK(sent[i].data[4] == NP_VERSION - i && sent[i].data[5] == NP_HELLO);
        CHECK(number(sent[i].data + 16, 8) == S.nonce);
        CHECK(callNs[calls - HELLOS + i] == sentNs);
    }
    CHECK(clockNs == sentNs + 2 * JOIN_WIRE_NS);
    CHECK(faults == 0);
    return 0;
}

/* h */
static int noV6(void) {
    if (startJoin(0)) return 1;
    CHECK(!npJoin(&S, &hostV6, JOIN_WAIT_NS));
    CHECK(S.over && S.reason == NP_END_NO_ANSWER);
    CHECK(strstr(S.why, "IPv6") != NULL);
    CHECK(strcmp(S.why, "the host's address is IPv6, and this system has no IPv6") == 0);
    CHECK(calls == 0);
    CHECK(clockNs == START_NS && waits == 0 && faults == 0);
    npClose(&S);
    return 0;
}

/* i, j: the first HELLO is answered. */
static int joins(int v6, const NetAddr* host) {
    if (startJoin(v6)) return 1;
    CHECK(npJoin(&S, host, JOIN_WAIT_NS));
    CHECK(calls == HELLOS);
    if (joined(host, START_NS)) return 1;
    npClose(&S);
    return 0;
}

/* k */
static int firstSendsFail(void) {
    if (startJoin(1)) return 1;
    refusing = HELLOS;
    CHECK(npJoin(&S, &peerAddr, JOIN_WAIT_NS));
    CHECK(refusing == 0 && calls == 2 * HELLOS);
    for (int i = 0; i < HELLOS; i++) CHECK(callNs[i] == START_NS);
    CHECK(againNs > START_NS + HELLO_AGAIN_NS);
    if (joined(&peerAddr, againNs)) return 1;
    npClose(&S);
    return 0;
}

/* w. The first address accepts every send. The second answers twice, the first answer short one page. */
static int silentFirst(int v6First) {
    NetAddr hosts[] = {v6First ? hostV6 : peerAddr, v6First ? peerAddr : hostV6};
    if (startJoin(1)) return 1;
    uint64_t nonce = S.nonce;
    silentAt = v6First ? &hostV6 : &peerAddr;
    loseSettings = 1;
    CHECK(npJoinAny(&S, hosts, 2, JOIN_WAIT_NS));
    CHECK(!S.over && S.token == nonce && netAddrEqual(&S.peer, &hosts[1]));
    CHECK(!loseSettings && memcmp(S.terms.settings, H.terms.settings, sizeof S.terms.settings) == 0);
    CHECK(calls == 3 * HELLOS && sentCount == calls);
    for (int i = 0; i < sentCount; i++) {
        CHECK(netAddrEqual(&sent[i].addr, i < HELLOS ? &hosts[0] : &hosts[1]));
        CHECK(sent[i].data[4] == NP_VERSION - i % HELLOS && sent[i].data[5] == NP_HELLO);
        CHECK(number(sent[i].data + 16, 8) == nonce);
    }
    CHECK(sentNs[0] == START_NS && sentNs[HELLOS] == againNs);
    CHECK(againNs > START_NS + HELLO_AGAIN_NS && againNs <= START_NS + HELLO_AGAIN_NS + 50 * MS_NS);
    CHECK(sentNs[2 * HELLOS] > againNs + HELLO_AGAIN_NS && clockNs == sentNs[2 * HELLOS] + 2 * JOIN_WIRE_NS);
    CHECK(clockNs < START_NS + JOIN_WAIT_NS && faults == 0);
    npClose(&S);
    return 0;
}

/* x. The first `refused` addresses refuse every send. The last burst goes to the first address. */
static int bothSilent(int refused) {
    NetAddr hosts[] = {hostV6, peerAddr};
    if (startJoin(1)) return 1;
    losing = 1;
    if (refused == 1) refuseAt = &hostV6;
    if (refused == 2) refusing = JOIN_BURSTS * HELLOS;
    CHECK(!npJoinAny(&S, hosts, 2, JOIN_WAIT_NS));
    CHECK(clockNs == START_NS + JOIN_WAIT_NS + 50 * MS_NS && faults == 0);
    CHECK(calls == JOIN_BURSTS * HELLOS && refusing == 0);
    for (int i = 0; i < calls; i++) {
        CHECK(callNs[i] == START_NS + (i / HELLOS) * JOIN_RETRY_NS);
        CHECK(netAddrEqual(&callAddr[i], &hosts[(i / HELLOS) % 2]));
    }
    if (refused == 2) {
        CHECK(sentCount == 0);
        CHECK(S.over && S.reason == NP_END_SEND_FAILED);
        CHECK(strcmp(S.why, "This computer could not send to the host. Check your network connection.") == 0);
    } else {
        CHECK(S.over && S.reason == NP_END_NO_ANSWER && strstr(S.why, "no answer") != NULL);
        CHECK(strcmp(S.why, "no answer (the address, the port, a firewall, or the code)") == 0);
        if (refused == 1) {
            CHECK(sentCount == JOIN_BURSTS / 2 * HELLOS);
            CHECK(netAddrEqual(&sent[0].addr, &peerAddr));
        } else {
            CHECK(sentCount >= 4 * HELLOS && calls == sentCount);
            CHECK(netAddrEqual(&sent[0].addr, &hostV6) && netAddrEqual(&sent[HELLOS].addr, &peerAddr));
            CHECK(netAddrEqual(&sent[2 * HELLOS].addr, &hostV6) && netAddrEqual(&sent[3 * HELLOS].addr, &peerAddr));
        }
    }
    npClose(&S);
    return 0;
}

/* x. One burst, only its last datagram accepted: a party page or the oldest HELLO. */
static int lastAccepted(int party) {
    uint8_t record[] = {1};
    if (startJoin(1)) return 1;
    if (party) CHECK(npSetParty(&S, record, sizeof record));
    losing = 1;
    refusing = HELLOS + party - 1;
    CHECK(!npJoin(&S, &peerAddr, HELLO_AGAIN_NS));
    CHECK(calls == HELLOS + party && sentCount == 1 && faults == 0);
    if (party) {
        CHECK(sent[0].data[5] == NP_PARTY);
        CHECK(S.over && S.reason == NP_END_SEND_FAILED);
    } else {
        CHECK(sent[0].data[5] == NP_HELLO && sent[0].data[4] == NP_VERSION_OLDEST);
        CHECK(S.over && S.reason == NP_END_NO_ANSWER);
    }
    npClose(&S);
    return 0;
}

/* x. The test loses every HELLO on the way. */
static int lostHellos(int blackout) {
    if (startJoin(1)) return 1;
    if (blackout) npTestBlackout(&S, JOIN_WAIT_NS + 50 * MS_NS);
    else S.testDrop = 1;
    CHECK(!npJoin(&S, &peerAddr, JOIN_WAIT_NS));
    CHECK(calls == 0 && faults == 0);
    CHECK(clockNs == START_NS + JOIN_WAIT_NS + 50 * MS_NS);
    CHECK(S.over && S.reason == NP_END_NO_ANSWER);
    npClose(&S);
    return 0;
}

/* y. No call at all for IPv6 without it, otherwise the first HELLO's calls all fail. */
static int firstUnavailable(int v6) {
    NetAddr hosts[] = {hostV6, peerAddr};
    if (startJoin(v6)) return 1;
    if (v6) refusing = HELLOS;
    CHECK(npJoinAny(&S, hosts, 2, JOIN_WAIT_NS));
    CHECK(refusing == 0 && calls == (v6 ? 2 : 1) * HELLOS);
    if (joined(&peerAddr, v6 ? againNs : START_NS)) return 1;
    npClose(&S);
    return 0;
}

/* The peer's INPUT with its first `count` inputs, as it sends it at its vblank count - 1 (or paused after it) while it
 * has none of the session's, to arrive `after` ns from now. In the order they arrive in. */
static void peerSays(uint64_t after, int count, int paused) {
    uint8_t p[NP_PACKET];
    layInput(p, 0, SHORT_DELAY, count, paused, SHORT_DELAY, (uint32_t)count - 1);
    wireNs = after;
    put(&incoming, &peerAddr, p, NP_PACKET);
}

/* l-o, q: the host up to vblank WAIT_AT, the clock there. The peer's one INPUT, at vblank 0, has its first input
 * alone, so every vblank before WAIT_AT goes through at once. */
static int startWait(void) {
    unsigned port1, port2;
    if (start(0, SHORT_DELAY)) return 1;
    CHECK(S.lostNs == NP_LOST_NS && S.silentNs == NP_SILENT_NS); /* npInit's */
    S.lostNs = LOST_LIMIT_NS;
    S.silentNs = SILENT_LIMIT_NS;
    S.note = noted;
    S.cancel = waitTurn;
    losing = 1;
    peerSays(0, 1, 0);
    for (uint32_t n = 0; n < WAIT_AT; n++) {
        CHECK(frame(n, &port1, &port2));
        CHECK(padsRight(n, port1, port2));
    }
    clockTo(vblankNs(WAIT_AT));
    CHECK(clockNs == vblankNs(WAIT_AT) && waits == 0 && noteCount == 0);
    return 0;
}

/* Vblank WAIT_AT goes through with both sides' pads, `after` ns after its time: when the missing input comes. */
static int waitEnds(uint64_t after) {
    unsigned port1, port2;
    CHECK(frame(WAIT_AT, &port1, &port2));
    CHECK(padsRight(WAIT_AT, port1, port2));
    CHECK(clockNs == vblankNs(WAIT_AT) + after);
    return 0;
}

/* The INPUTs of vblank WAIT_AT went out at its time and every AGAIN_NS after it through the clock `last`, at no other
 * time. */
static int sentAgain(uint64_t last) {
    uint64_t from = vblankNs(WAIT_AT);
    CHECK(sentCount == (int)((last - from) / AGAIN_NS) + 1);
    CHECK(sentCount <= (int)SDL_arraysize(sentNs));
    for (int i = 0; i < sentCount; i++) CHECK(sentNs[i] == from + (uint64_t)i * AGAIN_NS);
    return 0;
}

/* l */
static int resends(void) {
    if (startWait()) return 1;
    peerSays(53 * MS_NS, 2, 0); /* 1 ms before the fourth would go out */
    if (waitEnds(53 * MS_NS)) return 1;
    CHECK(sentCount == 3);
    if (sentAgain(clockNs)) return 1;
    for (int i = 0; i < 3; i++) CHECK(sentIs(i, SHORT_DELAY, NP_INPUTS, 0, WAIT_AT, WAIT_AT));
    CHECK(noteCount == 0 && faults == 0);
    npClose(&S);
    return 0;
}

/* m: the wait ends between the waiting note's limit and the lost one's. */
static int waitingNote(void) {
    uint64_t heard;
    if (startWait()) return 1;
    heard = clockNs + HEARD_NS;
    peerSays(HEARD_NS, 1, 0);
    peerSays(HEARD_NS + 1100 * MS_NS, 2, 0);
    if (waitEnds(HEARD_NS + 1100 * MS_NS)) return 1;
    CHECK(noteIs(0, NP_NOTE_WAITING, heard + WAITING_LIMIT_NS + STEP_NS));
    CHECK(noteCount == 1 && faults == 0);
    npClose(&S);
    return 0;
}

/* n: the wait ends between the lost note's limit and the silent one, with the peer's INPUT twice. */
static int lostNote(void) {
    uint64_t heard;
    if (startWait()) return 1;
    heard = clockNs + HEARD_NS;
    peerSays(HEARD_NS, 1, 0);
    peerSays(HEARD_NS + 1400 * MS_NS, 2, 0);
    peerSays(HEARD_NS + 1400 * MS_NS, 2, 0);
    if (waitEnds(HEARD_NS + 1400 * MS_NS)) return 1;
    CHECK(noteIs(0, NP_NOTE_WAITING, heard + WAITING_LIMIT_NS + STEP_NS));
    CHECK(noteIs(1, NP_NOTE_LOST, heard + LOST_LIMIT_NS + STEP_NS));
    CHECK(noteIs(2, NP_NOTE_RESUMED, heard + 1400 * MS_NS));
    CHECK(noteCount == 3 && faults == 0);
    npClose(&S);
    return 0;
}

/* o: with `again`, the peer's INPUT once more one step before the limit. It ends the connection's loss, not the wait,
 * and a second loss follows. */
static int silence(int again) {
    unsigned port1, port2;
    uint64_t heard;
    if (startWait()) return 1;
    heard = clockNs + HEARD_NS;
    peerSays(HEARD_NS, 1, 0);
    if (again) peerSays(HEARD_NS + SILENT_LIMIT_NS - STEP_NS, 1, 0);
    CHECK(!frame(WAIT_AT, &port1, &port2));
    CHECK(S.over && S.reason == NP_END_SILENT);
    CHECK(noteIs(0, NP_NOTE_WAITING, heard + WAITING_LIMIT_NS + STEP_NS));
    CHECK(noteIs(1, NP_NOTE_LOST, heard + LOST_LIMIT_NS + STEP_NS));
    if (again) {
        heard += SILENT_LIMIT_NS - STEP_NS;
        CHECK(noteIs(2, NP_NOTE_RESUMED, heard));
        CHECK(noteIs(3, NP_NOTE_LOST, heard + LOST_LIMIT_NS + STEP_NS));
    }
    CHECK(noteCount == (again ? 4 : 2));
    CHECK(turnNs == heard + SILENT_LIMIT_NS + STEP_NS);
    if (sentAgain(turnNs)) return 1;
    CHECK(faults == 0);
    npClose(&S);
    return 0;
}

/* p. With no INPUT sent yet lastSend is 0 and the clock is at 1 s, past the limit: before the first npFrame npIdle
 * sends nothing only because the lockstep has not started. */
static int idleSends(void) {
    unsigned port1, port2;
    if (start(0, SHORT_DELAY)) return 1;
    for (int i = 0; i < 3; i++) npIdle(&S);
    CHECK(calls == 0);
    CHECK(frame(0, &port1, &port2));
    CHECK(sentCount == 1 && sentIs(0, SHORT_DELAY, 1, 0, SHORT_DELAY, 0));
    npIdle(&S); /* the first call after the vblank */
    CHECK(sentCount == 1);
    for (int i = 0; i < 2; i++) { /* the limit counted from the vblank's INPUT, then from the pause's own */
        uint64_t last = clockNs;
        sentCount = 0;
        npIdle(&S);
        clockTo(last + PAUSE_LIMIT_NS / 2 + 1);
        npIdle(&S);
        CHECK(sentCount == 0);
        clockTo(last + PAUSE_LIMIT_NS);
        npIdle(&S);
        CHECK(sentCount == 0);
        clockTo(last + PAUSE_LIMIT_NS + 1);
        npIdle(&S);
        CHECK(sentCount == 1 && sentIs(0, SHORT_DELAY, 1, 1, SHORT_DELAY, 0));
    }
    CHECK(frame(1, &port1, &port2));
    CHECK(sentCount == 1 && sentIs(0, SHORT_DELAY, 2, 0, SHORT_DELAY, 1));
    sentCount = 0;
    clockTo(clockNs + 2 * PAUSE_LIMIT_NS);
    npIdle(&S); /* the first call after the vblank, long past the limit */
    CHECK(sentCount == 0);
    npIdle(&S);
    CHECK(sentCount == 1 && sentIs(0, SHORT_DELAY, 2, 1, SHORT_DELAY, 1));
    CHECK(frame(2, &port1, &port2));
    CHECK(sentCount == 1 && sentIs(0, SHORT_DELAY, 3, 0, SHORT_DELAY, 2));
    CHECK(waits == 0 && faults == 0);
    npClose(&S);
    return 0;
}

/* q: the pause is longer than the waiting and lost limits, but the peer is heard. Its INPUT at the end comes twice, and
 * once more at npIdle. */
static int pauseNotes(void) {
    uint64_t from;
    if (startWait()) return 1;
    from = clockNs;
    for (int i = 1; i <= 15; i++) peerSays((uint64_t)i * 100 * MS_NS, 1, 1);
    peerSays(1600 * MS_NS, 2, 0);
    peerSays(1600 * MS_NS, 2, 0);
    if (waitEnds(1600 * MS_NS)) return 1;
    CHECK(noteIs(0, NP_NOTE_PAUSED, from + 100 * MS_NS));
    CHECK(noteIs(1, NP_NOTE_BACK, from + 1600 * MS_NS));
    peerSays(0, 2, 0);
    npIdle(&S);
    CHECK(incoming.count == 0 && noteCount == 2 && faults == 0);
    npClose(&S);
    return 0;
}

static const NetAddr otherAddr = {{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 192, 0, 2, 2}, 7462};
static const NetAddr joinerAddr = {{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 192, 0, 2, 3}, 7463};

/* A HELLO of this version as the protocol has it, from a player with S's code and build who names no formation, party
 * or mode. */
static void layHello(uint8_t* p, uint64_t nonce, int region) {
    memset(p, 0, NP_PACKET);
    memcpy(p, "XGNP", 4);
    p[4] = NP_VERSION;
    p[5] = NP_HELLO;
    lay(p + 8, 8, S.compatId);
    lay(p + 16, 8, nonce);
    p[24] = (uint8_t)region;
    p[64] = NP_VERSION;
    lay(p + 72, 8, npSipHash(S.k0, S.k1, p, 72));
}

/* The i-th datagram sent is a WELCOME to `to`, for the HELLO with this nonce, with this NP_REFUSE_*. */
static int answerIs(int i, const NetAddr* to, uint64_t nonce, int refusal) {
    const uint8_t* p = sent[i].data;
    return i < sentCount && npValid(&S, p, sent[i].size) && p[5] == NP_WELCOME && number(p + 16, 8) == nonce &&
           p[25] == refusal && netAddrEqual(&sent[i].addr, to);
}

/* r's vblank n goes through at once with the right pads: a host's own input is port 1's, a joiner's port 2's. */
static int plays(int host, uint32_t n) {
    unsigned port1, port2;
    CHECK(frame(n, &port1, &port2));
    CHECK(host ? padsRight(n, port1, port2) : padsRight(n, port2, port1));
    return 0;
}

/* r. The peer's one INPUT comes at the vblank before NEXT_AT, with the inputs of both. 10 ms later npIdle takes the
 * HELLO: its first call after a vblank, so it sends no INPUT of its own. */
static int helloInSession(int host) {
    uint8_t p[NP_PACKET];
    uint64_t heard = vblankNs(NEXT_AT - 1);
    if (start(0, SHORT_DELAY)) return 1;
    S.host = host; /* all that npInit does with the side */
    S.note = noted;
    peerSays(heard - clockNs, 2, 0);
    for (uint32_t n = 0; n < NEXT_AT; n++) {
        if (plays(host, n)) return 1;
    }
    CHECK(S.lastHeard == heard && incoming.count == 0);
    clockTo(heard + 10 * MS_NS);
    layHello(p, NONCE, 'U');
    wireNs = 0;
    put(&incoming, &otherAddr, p, NP_PACKET);
    sentCount = 0;
    npIdle(&S);
    CHECK(incoming.count == 0);
    CHECK(sentCount == (host ? 1 : 0));
    if (host) CHECK(answerIs(0, &otherAddr, NONCE, NP_REFUSE_BUSY));
    CHECK(netAddrEqual(&S.peer, &peerAddr) && S.token == TOKEN);
    CHECK(S.lastHeard == heard);
    if (plays(host, NEXT_AT)) return 1;
    CHECK(sentCount == 1 && sentIs(0, SHORT_DELAY, NP_INPUTS, 0, NEXT_AT + 1, NEXT_AT)); /* to the peer */
    CHECK(S.lastHeard == heard && noteCount == 0);
    CHECK(waits == 0 && faults == 0);
    npClose(&S);
    return 0;
}

/* s, t, v, z: startJoin's joiner, and H a host whose own code answers in the script's place, on the same two queues.
 * One of them runs at a time. */
static int startBoth(void) {
    if (startJoin(1)) return 1;
    hostThere = 0;
    H.cancel = waitedTooLong;
    H.note = noted;
    CHECK(npOpen(&H, 0));
    return 0;
}

/* npJoin, with the host's answer to `hello` under way to it, ends for `reason` when that comes. `hello` is the HELLO
 * npJoin itself sends, byte for byte. */
static int joinRefused(const Datagram* answer, const uint8_t* hello, int reason) {
    uint64_t comes = clockNs + JOIN_WIRE_NS;
    wireNs = JOIN_WIRE_NS;
    put(&incoming, &peerAddr, answer->data, answer->size);
    sentCount = 0;
    CHECK(!npJoin(&S, &peerAddr, JOIN_WAIT_NS));
    CHECK(S.over && S.reason == reason);
    CHECK(clockNs == comes && incoming.count == 0);
    CHECK(sentCount == HELLOS && netAddrEqual(&sent[0].addr, &peerAddr));
    CHECK(sent[0].size == NP_PACKET && memcmp(sent[0].data, hello, NP_PACKET) == 0);
    CHECK(faults == 0);
    return 0;
}

/* s. H is in a session with the player at otherAddr when the joiner's HELLO comes. */
static int joinBusy(void) {
    unsigned port1, port2;
    uint8_t hello[NP_PACKET];
    Datagram answer;
    if (startBoth()) return 1;
    H.peer = otherAddr;
    H.token = NONCE;
    H.lastHeard = clockNs;
    CHECK(npFrame(&H, 0, 0, hashOf(0), &port1, &port2));
    layHello(hello, S.nonce, 'U');
    put(&incoming, &joinerAddr, hello, NP_PACKET);
    clockTo(clockNs + JOIN_WIRE_NS);
    sentCount = 0;
    npIdle(&H);
    CHECK(sentCount == 1 && answerIs(0, &joinerAddr, S.nonce, NP_REFUSE_BUSY));
    answer = sent[0];
    if (joinRefused(&answer, hello, NP_END_BUSY)) return 1;
    npClose(&H);
    npClose(&S);
    return 0;
}

/* t. The HELLO of region J comes first, the one of region U 10 ms later. */
static int otherRegion(void) {
    uint8_t hello[NP_PACKET], second[NP_PACKET];
    Datagram answer;
    if (startBoth()) return 1;
    S.region = 'J';
    layHello(hello, S.nonce, 'J');
    layHello(second, NONCE, 'U');
    put(&incoming, &joinerAddr, hello, NP_PACKET);
    wireNs = 2 * JOIN_WIRE_NS;
    put(&incoming, &otherAddr, second, NP_PACKET);
    CHECK(npHost(&H, JOIN_WAIT_NS));
    CHECK(!H.over && netAddrEqual(&H.peer, &otherAddr) && H.token == NONCE);
    CHECK(clockNs == START_NS + 2 * JOIN_WIRE_NS && incoming.count == 0);
    CHECK(answerIs(0, &joinerAddr, S.nonce, NP_REFUSE_REGION) && sentNs[0] == START_NS + JOIN_WIRE_NS);
    CHECK(answerIs(1, &otherAddr, NONCE, NP_REFUSE_NONE));
    CHECK(sentCount == 2 + npPages(&H)); /* the second player's settings, and nothing else to the first */
    for (int i = 2; i < sentCount; i++) CHECK(netAddrEqual(&sent[i].addr, &otherAddr));
    CHECK(noteIs(0, NP_NOTE_REFUSED, START_NS + JOIN_WIRE_NS) && noteCount == 1);
    answer = sent[0];
    if (joinRefused(&answer, hello, NP_END_REFUSED_REGION)) return 1;
    npClose(&H);
    npClose(&S);
    return 0;
}

/* u. The peer's INPUT of each vblank, with that vblank's one new input and the disc's hash `theirs`, comes one vblank
 * later; this side's hash is `mine`. Vblank 0 goes through without one. */
static int discs(uint64_t mine, uint64_t theirs, int ends) {
    unsigned port1, port2;
    if (start(1, SHORT_DELAY)) return 1;
    S.discHash = mine;
    for (uint32_t n = 0; n <= 2 * SHORT_DELAY; n++) {
        uint8_t p[NP_PACKET];
        if (n == 1 && ends) {
            CHECK(!frame(n, &port1, &port2));
            CHECK(S.over && S.reason == NP_END_DISC);
            break;
        }
        CHECK(frame(n, &port1, &port2));
        CHECK(padsRight(n, port1, port2));
        CHECK(sentCount > 0 && number(sent[0].data + 32, 8) == mine); /* what the other side compares */
        layInput(p, 0, n + SHORT_DELAY, 1, 0, n + SHORT_DELAY, n);
        lay(p + 32, 8, theirs);
        npSeal(&S, p, NP_INPUT);
        put(&incoming, &peerAddr, p, NP_PACKET);
    }
    CHECK(S.over == ends && waits == 0 && faults == 0);
    npClose(&S);
    return 0;
}

/* v. The same HELLO from another port gets the first answer there, leaving the peer and lastHeard alone. */
static int repeatHello(const uint8_t* hello, const NetAddr* from, const Datagram* first) {
    NetAddr peerBefore = H.peer;
    uint64_t heard = H.lastHeard;
    int before = noteCount;
    put(&incoming, from, hello, NP_PACKET);
    clockTo(clockNs + JOIN_WIRE_NS);
    sentCount = 0;
    npIdle(&H);
    CHECK(incoming.count == 0 && !answerIs(0, from, S.nonce, NP_REFUSE_BUSY));
    CHECK(sentCount == 3);
    for (int i = 0; i < 3; i++) {
        CHECK(netAddrEqual(&sent[i].addr, from));
        CHECK(sent[i].size == NP_PACKET && memcmp(sent[i].data, first[i].data, NP_PACKET) == 0);
    }
    CHECK(netAddrEqual(&H.peer, &peerBefore) && H.token == S.nonce);
    CHECK(H.lastHeard == heard && noteCount == before);
    return 0;
}

/* v, z. H played vblank 0 before the joiner had the whole answer. From the joiner's first INPUT both play at
 * the new address. */
static int movedFrame(NetAddr moved, uint32_t n, uint32_t delay) {
    unsigned port1, port2;
    sentCount = 0;
    CHECK(npFrame(&S, n, inputFor(0, n + delay), hashOf(n), &port1, &port2));
    CHECK(padsRight(n, port1, port2));
    CHECK(sentCount == 1 && sent[0].data[5] == NP_INPUT && netAddrEqual(&sent[0].addr, &peerAddr));
    put(&incoming, &moved, sent[0].data, sent[0].size);
    sentCount = 0;
    if (n == 0) {
        npTestResend(&H); /* take the joiner's first INPUT and send vblank 0's again */
    } else {
        CHECK(npFrame(&H, n, inputFor(1, n + delay), hashOf(n), &port1, &port2));
        CHECK(padsRight(n, port1, port2));
    }
    CHECK(netAddrEqual(&H.peer, &moved));
    CHECK(sentCount == 1 && sent[0].data[5] == NP_INPUT && netAddrEqual(&sent[0].addr, &moved));
    put(&incoming, &peerAddr, sent[0].data, sent[0].size);
    npIdle(&S);
    return 0;
}

/* v. H plays vblank 0 while the joiner is still waiting for the second page. Its first INPUT went to the old port. */
static int helloNewPort(void) {
    _Static_assert(HELLOS < SDL_arraysize(sent), "sent[] keeps the second HELLO's first datagram");
    uint8_t hello[NP_PACKET];
    Datagram first[3];
    NetAddr moved = joinerAddr;
    unsigned port1, port2;
    moved.port = 7464;
    if (startBoth()) return 1;
    layHello(hello, S.nonce, 'U');
    put(&incoming, &joinerAddr, hello, NP_PACKET);
    CHECK(npHost(&H, JOIN_WAIT_NS));
    CHECK(netAddrEqual(&H.peer, &joinerAddr) && H.token == S.nonce && H.token != 0);
    CHECK(sentCount == 3 && answerIs(0, &joinerAddr, S.nonce, NP_REFUSE_NONE));
    for (int i = 1; i < 3; i++) {
        CHECK(netAddrEqual(&sent[i].addr, &joinerAddr) && npValid(&S, sent[i].data, sent[i].size));
        CHECK(sent[i].data[5] == NP_SETTINGS && sent[i].data[16] == i - 1);
    }
    memcpy(first, sent, sizeof first);
    NpTerms terms = H.terms;
    uint32_t delay = (uint32_t)terms.delay;
    CHECK(npFrame(&H, 0, inputFor(1, delay), hashOf(0), &port1, &port2));
    CHECK(port1 == 0 && port2 == 0);
    clockTo(clockNs + HELLO_AGAIN_NS);
    if (repeatHello(hello, &moved, first)) return 1;

    /* Only the first two datagrams get through, then the whole answer after npJoin sends its HELLO again. */
    for (int i = 0; i < 2; i++) put(&incoming, &peerAddr, first[i].data, first[i].size);
    wireNs = HELLO_AGAIN_NS + 2 * JOIN_WIRE_NS;
    for (int i = 0; i < 3; i++) put(&incoming, &peerAddr, sent[i].data, sent[i].size);
    sentCount = 0;
    CHECK(npJoin(&S, &peerAddr, JOIN_WAIT_NS));
    CHECK(sentCount == 2 * HELLOS && incoming.count == 0);
    for (int i = 0; i < sentCount; i += HELLOS) {
        CHECK(netAddrEqual(&sent[i].addr, &peerAddr));
        CHECK(sent[i].size == NP_PACKET && memcmp(sent[i].data, hello, NP_PACKET) == 0);
    }
    CHECK(!S.over && S.token == H.token && netAddrEqual(&S.peer, &peerAddr));
    CHECK(S.terms.delay == terms.delay && S.terms.progress == terms.progress && S.terms.mode == terms.mode);
    CHECK(S.terms.table == terms.table && S.terms.config == terms.config);
    CHECK(memcmp(S.terms.party, terms.party, sizeof terms.party) == 0);
    CHECK(memcmp(S.terms.settings, terms.settings, sizeof terms.settings) == 0);

    wireNs = 0;
    uint64_t startNs = clockNs;
    for (uint32_t n = 0; n <= 2 * delay; n++) {
        at = n;
        clockTo(startNs + n * VBLANK_NS);
        if (movedFrame(moved, n, delay)) return 1;
        if (n == delay && repeatHello(hello, &joinerAddr, first)) return 1;
    }
    CHECK(noteCount == 1 && noteIs(0, NP_NOTE_MOVED, startNs) && faults == 0);
    npClose(&H);
    npClose(&S);
    return 0;
}

/* z. On each HELLO, give the host the whole burst from the joiner's address of that family. Its first answer
 * is held back. From the second, give the joiner one SETTINGS page, then the first answer's late WELCOME. */
static const NetAddr joinerV6 = {{0x20, 0x01, 0x0D, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3}, 7463};
static int bursts;

static int answerBurst(void) {
    const NetAddr* to = bursts == 0 ? &hostV6 : &peerAddr;
    const NetAddr* from = bursts == 0 ? &joinerV6 : &joinerAddr;
    const Datagram* d;
    CHECK(bursts < 3 && outgoing.count == HELLOS + npPartyPages(S.partyBytes));
    while ((d = take(&outgoing)) != NULL) {
        CHECK(netAddrEqual(&d->addr, to));
        CHECK(number(d->data + (d->data[5] == NP_HELLO ? 16 : 8), 8) == S.nonce);
        put(&incoming, from, d->data, d->size);
    }
    if (bursts == 0) {
        unsigned port1, port2;
        CHECK(npHost(&H, JOIN_WAIT_NS));
        CHECK(H.peerPartyBytes == S.partyBytes && memcmp(H.peerParty, S.party, S.partyBytes) == 0);
        CHECK(npFrame(&H, 0, inputFor(1, H.terms.delay), hashOf(0), &port1, &port2));
        CHECK(port1 == 0 && port2 == 0);
    } else {
        npIdle(&H);
    }
    CHECK(netAddrEqual(&H.peer, &joinerV6) && H.token == S.nonce && noteCount == 0);
    int replies = 0;
    while ((d = take(&outgoing)) != NULL) {
        if (d->data[5] == NP_INPUT) {
            CHECK(netAddrEqual(&d->addr, &joinerV6));
            continue;
        }
        CHECK(netAddrEqual(&d->addr, from) && replies <= H.pageCount);
        CHECK(memcmp(d->data, replies == 0 ? H.welcome : H.pages[replies - 1], NP_PACKET) == 0);
        if (bursts == 1 && replies == 1) {
            CHECK(d->data[5] == NP_SETTINGS);
            put(&incoming, &peerAddr, d->data, d->size);
            put(&incoming, &hostV6, H.welcome, NP_PACKET);
        }
        if (bursts == 2) put(&incoming, &peerAddr, d->data, d->size);
        replies++;
    }
    CHECK(replies == 1 + npPages(&H) + npPartyPages(H.partyBytes));
    bursts++;
    return 0;
}

static void pollBoth(void) {
    if (!faults && arrived(&outgoing) && answerBurst()) faults++;
}

static int bothReachHost(void) {
    NetAddr hosts[] = {hostV6, peerAddr};
    uint8_t hostParty[NP_PARTY_DATA + 1] = {1}, joinParty[NP_PARTY_DATA + 2] = {2};
    if (startBoth()) return 1;
    H.terms.mode = NP_MODE_PARTY;
    CHECK(npSetParty(&H, hostParty, sizeof hostParty));
    CHECK(npSetParty(&S, joinParty, sizeof joinParty));
    wireNs = 0;
    bursts = 0;
    S.poll = pollBoth;
    CHECK(npJoinAny(&S, hosts, 2, JOIN_WAIT_NS));
    S.poll = NULL;
    CHECK(bursts == 3 && faults == 0 && S.token == H.token && netAddrEqual(&S.peer, &peerAddr));
    CHECK(S.peerPartyBytes == sizeof hostParty && memcmp(S.peerParty, hostParty, sizeof hostParty) == 0);
    CHECK(memcmp(S.terms.settings, H.terms.settings, sizeof S.terms.settings) == 0);
    uint64_t startNs = clockNs;
    uint32_t delay = (uint32_t)H.terms.delay;
    for (uint32_t n = 0; n <= 2 * delay; n++) {
        at = n;
        clockTo(startNs + n * VBLANK_NS);
        if (movedFrame(joinerAddr, n, delay)) return 1;
    }
    CHECK(noteCount == 1 && noteIs(0, NP_NOTE_MOVED, startNs) && faults == 0);
    npClose(&H);
    npClose(&S);
    return 0;
}

int main(void) {
    int failed = 0;
    running = "a";
    failed += noAnswer();
    running = "b";
    failed += play(6, 0) || held(6, 0);
    running = "c, 4 lost";
    failed += play(6, 4) || held(6, 4);
    running = "c, 12 lost";
    failed += play(6, 12) || held(6, 12);
    running = "d";
    failed += nearPeer();
    running = "e";
    failed += lateInput();
    running = "f";
    failed += farAhead();
    running = "g";
    failed += gaps(0);
    running = "g, over 2^31";
    failed += gaps(0x80000000u - GAP_VBLANKS / 2);
    running = "g, up to 2^32";
    failed += gaps(0u - GAP_VBLANKS);
    running = "h";
    failed += noV6();
    running = "i";
    failed += joins(0, &peerAddr);
    running = "j";
    failed += joins(1, &hostV6);
    running = "k";
    failed += firstSendsFail();
    running = "l";
    failed += resends();
    running = "m";
    failed += waitingNote();
    running = "n";
    failed += lostNote();
    running = "o";
    failed += silence(0);
    running = "o, heard again";
    failed += silence(1);
    running = "p";
    failed += idleSends();
    running = "q";
    failed += pauseNotes();
    running = "r";
    failed += helloInSession(1);
    running = "r, a joiner";
    failed += helloInSession(0);
    running = "s";
    failed += joinBusy();
    running = "t";
    failed += otherRegion();
    running = "u, another disc";
    failed += discs(DISC, OTHER_DISC, 1);
    running = "u, the same disc";
    failed += discs(DISC, DISC, 0);
    running = "u, no hash here";
    failed += discs(0, OTHER_DISC, 0);
    running = "v";
    failed += helloNewPort();
    running = "w, IPv6 silent";
    failed += silentFirst(1);
    running = "w, IPv4 silent";
    failed += silentFirst(0);
    running = "x";
    failed += bothSilent(0);
    running = "x, first address refuses sends";
    failed += bothSilent(1);
    running = "x, all sends refused";
    failed += bothSilent(2);
    running = "x, only a party page sent";
    failed += lastAccepted(1);
    running = "x, only the oldest HELLO sent";
    failed += lastAccepted(0);
    running = "x, every HELLO dropped";
    failed += lostHellos(0);
    running = "x, blackout";
    failed += lostHellos(1);
    running = "y, IPv4 socket";
    failed += firstUnavailable(0);
    running = "y, sends refused";
    failed += firstUnavailable(1);
    running = "z";
    failed += bothReachHost();
    if (failed) {
        fprintf(stderr, "netplay_queuetest: %d of 41 runs failed (%d checks)\n", failed, checks);
        return 1;
    }
    printf("netplay_queuetest: %d checks, 0 failed\n", checks);
    return 0;
}
