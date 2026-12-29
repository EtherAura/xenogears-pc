/* Netplay's protocol and lockstep (netplay_core.c) over a loopback pair
 * (IPv4, and IPv6 where the system has it): addresses (host:port,
 * [ipv6]:port, their text), the packets' tags (SipHash-2-4 against the paper's vectors, every byte of a
 * packet covered, another code or size refused), the terms' ranges and the
 * settings' pages (each value within its range, the list's length), the
 * handshake (another code goes unanswered, another build is refused, the
 * right player connects), the lockstep queue (both sides get the same two
 * pads every vblank: each side's input of `delay` vblanks before, also with
 * lost datagrams), desync detection (both sides stop at the vblank whose
 * state hashes differ), leaving (BYE), and a pause's keep-alive (the other
 * side waits through it; without it, it gives up), a drop (nothing gets
 * through for a while, at the largest delay: the lockstep goes on from where
 * it stopped, the inputs sent before the drop sent again from the first the
 * other side lacks), an address change (the other side followed by its
 * session token), the versus formation player 2 chooses (or must), the
 * settings a session holds (settingsPin), party vs party (each side's party
 * record in PARTY pages: lost, repeated, out of order, a decoy record's pages
 * between them, a page with other bytes; a party the check refuses, either
 * side's, with the reason both ends get; none brought), and older builds
 * (an older joiner's HELLO answered "another build" in its own version, an
 * older host's answer to the joiner's older HELLO, a newer joiner's older
 * HELLO left by the host), and a host that answers from another address than
 * the one called (127.0.0.2 called, 127.0.0.1 answering, where the system has
 * both; and by hand from a second socket): the joiner goes on with the address
 * of the answer to its own nonce, and with no other. Each side runs in its own
 * thread, as two processes would. Settings stay in memory (XG_SETTINGS=none). */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system/net.h"
#include "system/netplay_core.h"
#include "system/settings.h"
#include "test/env.h"

static int checks;
#include "test/check.h"

#define FRAMES 600

typedef struct Side {
    NpSession s;
    const NetAddr* joinTo; /* the joiner's host */
    uint64_t waitNs;       /* the handshake's */
    int connected;
    int frames;
    int desyncAt;   /* this side's hash differs from this vblank on (-1: never) */
    int pauseAt;    /* this side pauses before this vblank (-1: never) ... */
    int pauseMs;    /* ... this long ... */
    int pauseIdle;  /* ... calling npIdle (the event pump) meanwhile, or not */
    int byeAt;      /* this side leaves before this vblank (-1: never) */
    int blackoutAt; /* nothing this side sends gets through from this vblank ... */
    int blackoutMs; /* ... for this long */
    int moveAt;     /* this side moves to a new socket (another port) at this vblank */
    int endedAt;    /* the vblank whose npFrame returned 0 (-1: none) */
    int notes[NP_NOTE_COUNT]; /* NP_NOTE_* seen */
    unsigned p1[FRAMES], p2[FRAMES];
    SDL_AtomicInt finished; /* run() is over */
    struct Side* other;     /* pair(): the other side, which this one answers until it is over too */
} Side;

static unsigned input(int host, uint32_t n) {
    return host ? (n * 37u + 1u) & 0xFFFFu : (n * 101u + 5u) & 0xFFFFu;
}

static uint64_t hashOf(uint32_t n) {
    return (uint64_t)n * 0x9E3779B97F4A7C15ull + 1;
}

static void noted(NpSession* s, int what, const char* text) {
    (void)text;
    Side* d = s->user;
    if (what >= 0 && what < NP_NOTE_COUNT) d->notes[what]++;
}

static int SDLCALL session(Side* d);

/* A side's session; once it has had all its vblanks it goes on answering
 * (as a game's next vblanks would) until the other side has had all of its:
 * the other may still lack the last inputs (sent again from the first it
 * lacks), and would otherwise wait for them in silence. */
static int SDLCALL run(void* data) {
    Side* d = data;
    int r = session(d);
    if (d->connected && !d->s.over && d->other != NULL) {
        uint64_t until = SDL_GetTicksNS() + 5000000000ull;
        while (!SDL_GetAtomicInt(&d->other->finished) && SDL_GetTicksNS() < until) {
            npTestResend(&d->s);
            SDL_Delay(5);
        }
    }
    SDL_SetAtomicInt(&d->finished, 1);
    return r;
}

static int SDLCALL session(Side* d) {
    d->endedAt = -1;
    d->connected = d->s.host ? npHost(&d->s, d->waitNs) : npJoin(&d->s, d->joinTo, d->waitNs);
    if (!d->connected) return 0;
    for (int n = 0; n < d->frames; n++) {
        if (n == d->byeAt) {
            npBye(&d->s, 7);
            d->endedAt = n;
            return 0;
        }
        if (n == d->blackoutAt) npTestBlackout(&d->s, (uint64_t)d->blackoutMs * 1000000ull);
        if (n == d->moveAt && !npTestMove(&d->s)) return 0;
        if (n == d->pauseAt) {
            uint64_t until = SDL_GetTicksNS() + (uint64_t)d->pauseMs * 1000000ull;
            while (SDL_GetTicksNS() < until) {
                if (d->pauseIdle) npIdle(&d->s);
                SDL_Delay(5);
            }
        }
        uint64_t h = hashOf((uint32_t)n) ^ (d->desyncAt >= 0 && n >= d->desyncAt ? 1u : 0u);
        if (!npFrame(&d->s, (uint32_t)n, input(d->s.host, (uint32_t)n), h, &d->p1[n], &d->p2[n])) {
            d->endedAt = n;
            return 0;
        }
    }
    return 0;
}

static void side(Side* d, int host, const char* code, uint64_t exe) {
    memset(d, 0, sizeof *d);
    npInit(&d->s, host, code, exe, 'U');
    d->s.note = noted;
    d->s.user = d;
    d->waitNs = 3000000000ull;
    d->s.silentNs = 3000000000ull; /* a failing case ends sooner */
    d->frames = FRAMES;
    d->desyncAt = d->pauseAt = d->byeAt = d->blackoutAt = d->moveAt = -1;
}

/* A host on a free loopback port and a joiner for it (over ::1 with `v6`; at
 * 127.0.0.2 with `callSecond`), run to the end. */
static NetAddr hostAddr;
static int v6;
static int callSecond;

/* 127.0.0.2 and a port. */
static int secondLoopback(NetAddr* out, int port) {
    char text[32];
    snprintf(text, sizeof text, "127.0.0.2:%d", port);
    return netResolveHostPort(text, out);
}

static int pair(Side* h, Side* j) {
    if (!npOpen(&h->s, 0) || !npOpen(&j->s, 0)) return 0;
    netLoopback(&hostAddr, v6, netLocalPort(h->s.s));
    if (callSecond && !secondLoopback(&hostAddr, netLocalPort(h->s.s))) return 0;
    j->joinTo = &hostAddr;
    h->other = j;
    j->other = h;
    SDL_Thread* a = SDL_CreateThread(run, "host", h);
    SDL_Thread* b = SDL_CreateThread(run, "join", j);
    SDL_WaitThread(a, NULL);
    SDL_WaitThread(b, NULL);
    npClose(&h->s);
    npClose(&j->s);
    return 1;
}

static Side H, J, X;

/* 20 settings, setting i within 0..i*10; the host's value i*7 (in range). */
static void settings(NpSession* s, int host) {
    s->settingsCount = 20;
    for (int i = 0; i < 20; i++) {
        s->settingsLo[i] = 0;
        s->settingsHi[i] = (uint16_t)(i * 10);
        s->terms.settings[i] = (uint16_t)(host ? i * 7 : 0);
    }
}

static int packets(void) {
    /* SipHash-2-4: key 00..0f, messages 00.. of 0, 8, 15 and 63 bytes */
    uint8_t k[16], m[64];
    for (int i = 0; i < 16; i++) k[i] = (uint8_t)i;
    for (int i = 0; i < 64; i++) m[i] = (uint8_t)i;
    uint64_t k0 = 0, k1 = 0;
    for (int i = 7; i >= 0; i--) k0 = k0 << 8 | k[i], k1 = k1 << 8 | k[8 + i];
    CHECK(npSipHash(k0, k1, m, 0) == 0x726fdb47dd0e0e31ull);
    CHECK(npSipHash(k0, k1, m, 8) == 0x93f5f5799a932462ull);
    CHECK(npSipHash(k0, k1, m, 15) == 0xa129ca6149be45e5ull);
    CHECK(npSipHash(k0, k1, m, 63) == 0x958a324ceb064572ull);

    NpSession a, b;
    npInit(&a, 1, "orange", 1, 'U');
    npInit(&b, 0, "orange", 1, 'U');
    uint8_t p[NP_PACKET] = {0};
    for (int i = 8; i < 56; i++) p[i] = (uint8_t)(i * 7);
    npSeal(&a, p, NP_INPUT);
    CHECK(npValid(&a, p, NP_PACKET) && npValid(&b, p, NP_PACKET)); /* the same code: the same key */
    CHECK(!npValid(&a, p, NP_PACKET - 1) && !npValid(&a, p, NP_PACKET + 1));
    for (int i = 0; i < NP_PACKET; i++) { /* any byte changed: dropped */
        uint8_t q[NP_PACKET];
        memcpy(q, p, sizeof q);
        q[i] ^= 0x10;
        CHECK(!npValid(&a, q, NP_PACKET));
    }
    NpSession c;
    npInit(&c, 0, "orangf", 1, 'U');
    CHECK(!npValid(&c, p, NP_PACKET)); /* another code */
    npSeal(&a, p, NP_PARTY + 1);
    CHECK(!npValid(&a, p, NP_PACKET)); /* a kind of no use */
    npSealVersion(&a, p, NP_INPUT, NP_VERSION - 1);
    CHECK(!npValid(&a, p, NP_PACKET) && npOlder(&a, p, NP_PACKET, NP_INPUT) == NP_VERSION - 1 &&
          npOlder(&a, p, NP_PACKET, NP_HELLO) == 0); /* an older build's: not one of this version's */
    npSealVersion(&a, p, NP_INPUT, NP_VERSION_OLDEST - 1);
    CHECK(npOlder(&a, p, NP_PACKET, NP_INPUT) == 0);

    /* the terms: within range in and out, out of range refused */
    NpTerms t, u;
    memset(&t, 0, sizeof t);
    t.delay = 7;
    t.progress = 1000;
    memset(p, 0, sizeof p);
    npPutTerms(p, &t);
    CHECK(npGetTerms(p, &u) && u.delay == 7 && u.progress == 1000 && u.mode == NP_MODE_BATTLING);
    /* a versus battle's: the formation and the party */
    NpTerms v = t;
    v.mode = NP_MODE_VERSUS;
    v.table = NP_TABLES - 1;
    v.config = 15;
    v.party[0] = 0;
    v.party[1] = 10;
    v.party[2] = 255;
    npPutTerms(p, &v);
    CHECK(npGetTerms(p, &u) && u.mode == NP_MODE_VERSUS && u.table == NP_TABLES - 1 && u.config == 15 &&
          u.party[0] == 0 && u.party[1] == 10 && u.party[2] == 255);
    NpTerms w = v;
    w.table = NP_TABLES;
    npPutTerms(p, &w);
    CHECK(!npGetTerms(p, &u));
    w = v;
    w.config = 16;
    npPutTerms(p, &w);
    CHECK(!npGetTerms(p, &u));
    w = v;
    w.party[0] = 255; /* nobody first */
    npPutTerms(p, &w);
    CHECK(!npGetTerms(p, &u));
    w = v;
    w.party[2] = 16;
    npPutTerms(p, &w);
    CHECK(!npGetTerms(p, &u));
    w = v;
    w.party[1] = 11; /* past the 11 characters (m26C_party[11]) */
    npPutTerms(p, &w);
    CHECK(!npGetTerms(p, &u));
    w = v;
    w.mode = NP_MODE_ROSTER;
    npPutTerms(p, &w);
    CHECK(npGetTerms(p, &u) && u.mode == NP_MODE_ROSTER);
    w.party[2] = 11;
    npPutTerms(p, &w);
    CHECK(!npGetTerms(p, &u));
    /* a minigame's: which, and its terms' low seven bits (the program checks them against its own list) */
    w = v;
    w.mode = NP_MODE_MINIGAME;
    w.table = NP_MINIGAMES - 1;
    w.config = NP_MINIGAME_TWO_PLAYERS | 4;
    npPutTerms(p, &w);
    CHECK(npGetTerms(p, &u) && u.mode == NP_MODE_MINIGAME && u.table == NP_MINIGAMES - 1 &&
          u.config == (NP_MINIGAME_TWO_PLAYERS | 4));
    w.table = NP_MINIGAMES;
    npPutTerms(p, &w);
    CHECK(!npGetTerms(p, &u));
    w.table = 0;
    w.config = 4; /* the second side the minigame's own COM's: a match the joiner watches */
    npPutTerms(p, &w);
    CHECK(npGetTerms(p, &u) && u.config == 4);
    w.config = NP_MINIGAME_TWO_PLAYERS | 0x20 | NP_MINIGAME_COM2; /* the port's COM on both sides */
    npPutTerms(p, &w);
    CHECK(npGetTerms(p, &u) && u.config == (NP_MINIGAME_TERMS & ~0xF));
    w.config = NP_MINIGAME_TWO_PLAYERS | 0x80; /* past the terms' bits */
    npPutTerms(p, &w);
    CHECK(!npGetTerms(p, &u));
    /* ... and each side's own character in the party's first two places: one of the eleven or of the card
     * table's five (the program checks them against the minigame), or none */
    w.config = NP_MINIGAME_TWO_PLAYERS;
    w.party[0] = 10;
    w.party[1] = 255;
    npPutTerms(p, &w);
    CHECK(npGetTerms(p, &u) && u.party[0] == 10 && u.party[1] == 255);
    w.party[0] = 11;
    w.party[1] = NP_MINIGAME_LOOKS - 1;
    npPutTerms(p, &w);
    CHECK(npGetTerms(p, &u) && u.party[0] == 11 && u.party[1] == NP_MINIGAME_LOOKS - 1);
    w.party[0] = NP_MINIGAME_LOOKS;
    npPutTerms(p, &w);
    CHECK(!npGetTerms(p, &u));
    w.party[0] = 255;
    w.party[1] = NP_MINIGAME_LOOKS;
    npPutTerms(p, &w);
    CHECK(!npGetTerms(p, &u));
    w = v;
    w.mode = NP_MODE_MINIGAME + 1;
    w.table = 0;
    w.config = NP_MINIGAME_TWO_PLAYERS;
    npPutTerms(p, &w);
    CHECK(!npGetTerms(p, &u));
    t.delay = 0;
    npPutTerms(p, &t);
    CHECK(!npGetTerms(p, &u));
    t.delay = 16;
    npPutTerms(p, &t);
    CHECK(!npGetTerms(p, &u));
    t.delay = 1;
    t.progress = 1001;
    npPutTerms(p, &t);
    CHECK(!npGetTerms(p, &u));

    /* the settings: 20 on two pages, each within its range */
    settings(&a, 1);
    settings(&b, 0);
    CHECK(npPages(&a) == 2 && npPages(&b) == 2);
    NpTerms got;
    memset(&got, 0, sizeof got);
    for (int page = 0; page < 2; page++) {
        int pg = -1;
        npPutSettings(&a, p, page, 77);
        CHECK(npGetSettings(&b, p, &got, &pg) && pg == page);
    }
    for (int i = 0; i < 20; i++) CHECK(got.settings[i] == a.terms.settings[i]);
    npPutSettings(&a, p, 1, 77);
    p[20 + 2 * 1] = 191; /* setting 19 (page 1, 2nd) above its range 0..190 */
    p[21 + 2 * 1] = 0;
    int pg;
    CHECK(!npGetSettings(&b, p, &got, &pg));
    npPutSettings(&a, p, 0, 77);
    b.settingsCount = 19; /* another list */
    CHECK(!npGetSettings(&b, p, &got, &pg));
    return 0;
}

/* Both sides' pads every vblank: the same, and the inputs `delay` before. */
static int lockstep(int delay, unsigned drop, int overV6, int hostSave) {
    v6 = overV6;
    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    H.s.terms.delay = delay;
    H.s.terms.progress = 123;
    H.s.terms.mode = NP_MODE_VERSUS;
    H.s.terms.table = 2;
    H.s.terms.config = 1;
    H.s.terms.party[0] = 0;
    H.s.terms.party[1] = 2;
    H.s.terms.party[2] = 255;
    uint8_t record[1000];
    if (hostSave) {
        for (int i = 0; i < (int)sizeof record; i++) record[i] = i;
        CHECK(npSetParty(&H.s, record, sizeof record));
    }
    H.s.testDrop = J.s.testDrop = drop;
    settings(&H.s, 1);
    settings(&J.s, 0);
    CHECK(pair(&H, &J));
    v6 = 0;
    CHECK(H.connected && J.connected);
    CHECK(netAddrIsV4(&H.s.peer) == !overV6 && netAddrIsV4(&J.s.peer) == !overV6);
    CHECK(J.s.terms.delay == delay && J.s.terms.progress == 123);
    CHECK(J.s.terms.mode == NP_MODE_VERSUS && J.s.terms.table == 2 && J.s.terms.config == 1 &&
          J.s.terms.party[0] == 0 && J.s.terms.party[1] == 2 && J.s.terms.party[2] == 255);
    CHECK(H.s.peerPartyBytes == 0);
    CHECK(J.s.peerPartyBytes == (hostSave ? (int)sizeof record : 0));
    if (hostSave) CHECK(memcmp(J.s.peerParty, record, sizeof record) == 0);
    for (int i = 0; i < 20; i++) CHECK(J.s.terms.settings[i] == i * 7); /* the host's, through the handshake */
    if (H.endedAt != -1 || J.endedAt != -1)
        fprintf(stderr, "host ended %d (%s), joiner %d (%s)\n", H.endedAt, H.s.why, J.endedAt, J.s.why);
    CHECK(H.endedAt == -1 && J.endedAt == -1);
    for (int n = 0; n < FRAMES; n++) {
        unsigned e1 = n < delay ? 0 : input(1, (uint32_t)(n - delay));
        unsigned e2 = n < delay ? 0 : input(0, (uint32_t)(n - delay));
        CHECK(H.p1[n] == J.p1[n] && H.p2[n] == J.p2[n]);
        CHECK(H.p1[n] == e1 && H.p2[n] == e2);
    }
    return 0;
}

static int handshake(void) {
    /* another code: no answer for the joiner; the host goes on waiting */
    side(&H, 1, "orange", 42);
    side(&J, 0, "lemon", 42);
    H.waitNs = J.waitNs = 600000000ull;
    CHECK(pair(&H, &J));
    CHECK(!H.connected && !J.connected);
    CHECK(strstr(J.s.why, "no answer") != NULL && strstr(H.s.why, "nobody joined") != NULL);
    CHECK(J.s.reason == NP_END_NO_ANSWER && H.s.reason == NP_END_NOBODY);

    /* another build: refused, and the host takes the next one */
    side(&H, 1, "orange", 42);
    side(&X, 0, "orange", 43);
    side(&J, 0, "orange", 42);
    H.frames = J.frames = 30;
    CHECK(npOpen(&H.s, 0) && npOpen(&X.s, 0) && npOpen(&J.s, 0));
    netLoopback(&hostAddr, 0, netLocalPort(H.s.s));
    X.joinTo = J.joinTo = &hostAddr;
    X.frames = 0;
    SDL_Thread* a = SDL_CreateThread(run, "host", &H);
    SDL_Thread* x = SDL_CreateThread(run, "other build", &X);
    SDL_WaitThread(x, NULL);
    SDL_Thread* b = SDL_CreateThread(run, "join", &J);
    SDL_WaitThread(a, NULL);
    SDL_WaitThread(b, NULL);
    npClose(&H.s);
    npClose(&X.s);
    npClose(&J.s);
    CHECK(!X.connected && strstr(X.s.why, "another version") != NULL && X.s.reason == NP_END_REFUSED_BUILD);
    CHECK(H.notes[NP_NOTE_REFUSED] >= 1);
    CHECK(H.connected && J.connected && H.endedAt == -1 && J.endedAt == -1);
    return 0;
}

static int ends(void) {
    /* a desync at vblank 300 on the joiner's side: both stop there */
    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    J.desyncAt = 300;
    CHECK(pair(&H, &J));
    CHECK(H.s.over && J.s.over);
    CHECK(strstr(H.s.why, "desync at vblank 300:") != NULL && strstr(J.s.why, "desync at vblank 300:") != NULL);
    CHECK(H.endedAt >= 300 && H.endedAt <= 300 + 3 && J.endedAt >= 300 && J.endedAt <= 300 + 3);
    CHECK(H.s.reason == NP_END_DESYNC && J.s.reason == NP_END_DESYNC && H.s.endFrame == 300 && J.s.endFrame == 300);

    /* the joiner leaves at vblank 200: the host ends with it, at a vblank from
     * `first` to `last` whatever the speed of either thread. The joiner plays
     * its last vblank, byeAt - 1, only with the host's input for it, which the
     * host sends `delay` vblanks before and ahead of that vblank's receive:
     * the BYE can be read in that very vblank, never in an earlier one. The
     * joiner's last input is for byeAt - 1 + delay: the host cannot play the
     * vblank after it, and waits there for the BYE. */
    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    J.byeAt = 200;
    CHECK(pair(&H, &J));
    int first = J.byeAt - 1 - H.s.terms.delay, last = J.byeAt + H.s.terms.delay;
    if (!(H.s.over && strstr(H.s.why, "left the session") != NULL && H.endedAt >= first && H.endedAt <= last))
        fprintf(stderr, "host over %d (%s), reason %d, ended %d (%d..%d)\n", H.s.over, H.s.why, H.s.reason, H.endedAt,
                first, last);
    CHECK(H.s.over && strstr(H.s.why, "left the session") != NULL && H.endedAt >= first && H.endedAt <= last);
    CHECK(H.s.reason == NP_END_LEFT && H.s.peerEnd == 7); /* the end the BYE gave */

    /* a pause of 0.6 s with a 0.3 s silence limit: kept alive, both go on */
    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    H.s.silentNs = J.s.silentNs = 300000000ull;
    H.pauseAt = 250;
    H.pauseMs = 600;
    H.pauseIdle = 1;
    CHECK(pair(&H, &J));
    CHECK(H.endedAt == -1 && J.endedAt == -1);
    CHECK(J.notes[NP_NOTE_PAUSED] == 1 && J.notes[NP_NOTE_BACK] == 1);
    for (int n = 0; n < FRAMES; n++) CHECK(H.p1[n] == J.p1[n] && H.p2[n] == J.p2[n]);

    /* the same pause without the event pump: the joiner gives up */
    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    H.s.silentNs = J.s.silentNs = 300000000ull;
    H.pauseAt = 250;
    H.pauseMs = 600;
    CHECK(pair(&H, &J));
    CHECK(J.s.over && strstr(J.s.why, "stopped answering") != NULL && J.s.reason == NP_END_SILENT);
    return 0;
}

/* A session's settings: the pin wins over the file's value and the
 * environment, a change is ignored, and it is never written. */
static int pins(void) {
    CHECK(testSetEnv("XG_SETTINGS", "none") == 0 && testSetEnv("XG_DIFFICULTY", "hard") == 0);
    settingsSet("text_speed", "2");
    CHECK(SDL_strcmp(settingsGet("difficulty"), "hard") == 0 && settingsOverride("difficulty") != NULL);
    settingsPin("difficulty", "normal");
    settingsPin("text_speed", "4");
    CHECK(settingsPinned("difficulty") && settingsPinned("text_speed") && !settingsPinned("volume"));
    CHECK(SDL_strcmp(settingsGet("difficulty"), "normal") == 0 && settingsOverride("difficulty") == NULL);
    CHECK(settingsInt("text_speed", 1) == 4);
    settingsSet("difficulty", "hard");
    settingsSetInt("text_speed", 8);
    CHECK(SDL_strcmp(settingsGet("difficulty"), "normal") == 0 && settingsInt("text_speed", 1) == 4);
    settingsSet("volume", "50"); /* others as ever */
    CHECK(settingsInt("volume", 0) == 50 && !settingsPinned("volume"));
    return 0;
}

/* Whether this system has IPv6 (a dual-stack socket): else the IPv6 run is
 * an IPv4 one, said so. */
static int haveV6(void) {
    netInit();
    NetSocket* s = netOpen(0);
    int yes = s != NULL && netSocketV6(s);
    netClose(s);
    netQuit();
    if (!yes) printf("netplaytest: no IPv6 here: its lockstep run goes over IPv4\n");
    return yes;
}

/* Addresses: "host:port", "[ipv6]:port", their text; refused forms. */
static int addresses(void) {
    NetAddr a, b;
    char text[80];
    netInit();
    CHECK(netResolveHostPort("127.0.0.1:7461", &a) && netAddrIsV4(&a) && a.port == 7461);
    netLoopback(&b, 0, 7461);
    CHECK(netAddrEqual(&a, &b));
    netAddrText(&a, text, sizeof text);
    CHECK(strcmp(text, "127.0.0.1:7461") == 0);
    CHECK(netResolveHostPort("[::1]:7462", &a) && !netAddrIsV4(&a) && a.port == 7462);
    netLoopback(&b, 1, 7462);
    CHECK(netAddrEqual(&a, &b));
    netAddrText(&a, text, sizeof text);
    CHECK(strcmp(text, "[::1]:7462") == 0);
    CHECK(netResolveHostPort("[2001:db8::5]:9", &a) && a.ip[0] == 0x20 && a.ip[1] == 0x01 && a.ip[15] == 5);
    netAddrText(&a, text, sizeof text);
    CHECK(strcmp(text, "[2001:db8::5]:9") == 0);
    CHECK(!netResolveHostPort("::1:7461", &a)); /* IPv6 with a port needs [] */
    CHECK(!netResolveHostPort("127.0.0.1", &a) && !netResolveHostPort("127.0.0.1:0", &a));
    CHECK(!netResolveHostPort("[::1]", &a) && !netResolveHostPort("[]:5", &a));
    netQuit();
    return 0;
}

/* A versus battle's formation: player 2's when the host lets it choose (and
 * refused without one), the host's otherwise. */
static void versusHost(Side* h, int pick) {
    h->s.terms.mode = NP_MODE_VERSUS;
    h->s.terms.pick = pick;
    h->s.terms.table = 2;
    h->s.terms.config = 1;
    h->s.terms.party[0] = 0;
    h->s.terms.party[1] = 2;
    h->s.terms.party[2] = 255;
    h->frames = 20;
}

/* A minigame for two players (the terms' bit 4), its opponent 3. */
static void minigameHost(Side* h) {
    h->s.terms.mode = NP_MODE_MINIGAME;
    h->s.terms.table = 0;
    h->s.terms.config = NP_MINIGAME_TWO_PLAYERS | 3;
    h->frames = 20;
}

static int picks(void) {
    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    versusHost(&H, 1);
    J.frames = 20;
    J.s.hasPick = 1;
    J.s.pickTable = NP_TABLES - 1;
    J.s.pickConfig = 15;
    CHECK(pair(&H, &J));
    CHECK(H.connected && J.connected);
    CHECK(H.s.terms.table == NP_TABLES - 1 && H.s.terms.config == 15 && J.s.terms.table == NP_TABLES - 1 &&
          J.s.terms.config == 15 && J.s.terms.party[1] == 2);

    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    versusHost(&H, 1);
    H.waitNs = J.waitNs = 600000000ull;
    CHECK(pair(&H, &J));
    CHECK(!J.connected && J.s.reason == NP_END_PICK && H.notes[NP_NOTE_REFUSED] >= 1);

    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    versusHost(&H, 0);
    J.frames = 20;
    J.s.hasPick = 1;
    J.s.pickTable = 7;
    J.s.pickConfig = 3;
    CHECK(pair(&H, &J));
    CHECK(H.connected && J.connected && J.s.terms.table == 2 && J.s.terms.config == 1);

    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    versusHost(&H, 0);
    J.s.battlingOnly = 1;
    H.waitNs = J.waitNs = 600000000ull;
    CHECK(pair(&H, &J));
    CHECK(!J.connected && J.s.reason == NP_END_REFUSED_MODE);
    CHECK(!H.connected && H.s.reason == NP_END_NOBODY);

    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    J.s.battlingOnly = 1;
    H.frames = J.frames = 20;
    CHECK(pair(&H, &J));
    CHECK(H.connected && J.connected && J.s.terms.mode == NP_MODE_BATTLING);

    /* a minigame: the joiner that asks for one plays the host's, with its terms */
    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    minigameHost(&H);
    J.s.minigameOnly = 1;
    J.frames = 20;
    CHECK(pair(&H, &J));
    CHECK(H.connected && J.connected && J.s.terms.mode == NP_MODE_MINIGAME && J.s.terms.table == 0 &&
          J.s.terms.config == (NP_MINIGAME_TWO_PLAYERS | 3));
    CHECK(H.s.terms.party[1] == 255 && J.s.terms.party[1] == 255); /* the joiner named no character */

    /* ... each side's own character: the host's in its terms, the joiner's from its HELLO, the same on both
     * sides once connected */
    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    minigameHost(&H);
    H.s.terms.party[0] = 3;
    H.s.terms.party[1] = 9; /* (never the host's to say where the joiner plays that side) */
    J.s.minigameOnly = 1;
    J.s.minigameAs = 7; /* the character 6 */
    J.frames = 20;
    CHECK(pair(&H, &J));
    CHECK(H.connected && J.connected);
    CHECK(H.s.terms.party[0] == 3 && H.s.terms.party[1] == 6 && J.s.terms.party[0] == 3 && J.s.terms.party[1] == 6);
    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    minigameHost(&H);
    H.s.terms.party[0] = 255;
    J.s.minigameOnly = 1;
    J.s.minigameAs = NP_MINIGAME_LOOKS + 1; /* no such character: none named */
    J.frames = 20;
    CHECK(pair(&H, &J));
    CHECK(H.connected && J.connected && H.s.terms.party[0] == 255 && J.s.terms.party[0] == 255);
    CHECK(H.s.terms.party[1] == 255 && J.s.terms.party[1] == 255);
    /* ... the second side the COM's: its character is the host's to say, whatever the joiner names */
    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    minigameHost(&H);
    H.s.terms.config = NP_MINIGAME_TWO_PLAYERS | NP_MINIGAME_COM2;
    H.s.terms.party[0] = 3;
    H.s.terms.party[1] = 9;
    J.s.minigameOnly = 1;
    J.s.minigameAs = 7;
    J.frames = 20;
    CHECK(pair(&H, &J));
    CHECK(H.connected && J.connected && J.s.terms.config == (NP_MINIGAME_TWO_PLAYERS | NP_MINIGAME_COM2));
    CHECK(H.s.terms.party[0] == 3 && H.s.terms.party[1] == 9 && J.s.terms.party[0] == 3 && J.s.terms.party[1] == 9);

    /* ... one that did not ask is refused (a formation's player never lands in a card game) */
    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    minigameHost(&H);
    H.waitNs = J.waitNs = 600000000ull;
    CHECK(pair(&H, &J));
    CHECK(!J.connected && J.s.reason == NP_END_REFUSED_MODE && H.notes[NP_NOTE_REFUSED] >= 1);
    CHECK(!H.connected && H.s.reason == NP_END_NOBODY);

    /* ... as is one that asked for Gear Battling */
    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    minigameHost(&H);
    J.s.battlingOnly = 1;
    H.waitNs = J.waitNs = 600000000ull;
    CHECK(pair(&H, &J));
    CHECK(!J.connected && J.s.reason == NP_END_REFUSED_MODE);

    /* ... and one that asks for a minigame of a host that plays Battling, or a versus battle */
    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    J.s.minigameOnly = 1;
    H.waitNs = J.waitNs = 600000000ull;
    CHECK(pair(&H, &J));
    CHECK(!J.connected && J.s.reason == NP_END_REFUSED_MODE);
    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    versusHost(&H, 0);
    J.s.minigameOnly = 1;
    H.waitNs = J.waitNs = 600000000ull;
    CHECK(pair(&H, &J));
    CHECK(!J.connected && J.s.reason == NP_END_REFUSED_MODE);
    return 0;
}

/* A drop and an address change: the lockstep goes on where it stopped. */
static int drops(void) {
    /* the host's datagrams lost for 1.2 s at the largest delay: the joiner
     * stops, the host runs `delay` frames ahead and stops too; then the host's
     * inputs from the first the joiner lacks */
    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    H.s.terms.delay = 15;
    H.s.lostNs = J.s.lostNs = 300000000ull;
    H.blackoutAt = 200;
    H.blackoutMs = 1200;
    CHECK(pair(&H, &J));
    CHECK(H.endedAt == -1 && J.endedAt == -1);
    CHECK(J.notes[NP_NOTE_LOST] == 1 && J.notes[NP_NOTE_RESUMED] == 1);
    for (int n = 0; n < FRAMES; n++) {
        unsigned e1 = n < 15 ? 0 : input(1, (uint32_t)(n - 15)), e2 = n < 15 ? 0 : input(0, (uint32_t)(n - 15));
        CHECK(H.p1[n] == J.p1[n] && H.p2[n] == J.p2[n] && H.p1[n] == e1 && H.p2[n] == e2);
    }

    /* the joiner on another port at vblank 300 (a NAT's new mapping): followed */
    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    J.moveAt = 300;
    CHECK(pair(&H, &J));
    CHECK(H.endedAt == -1 && J.endedAt == -1 && H.notes[NP_NOTE_MOVED] == 1);
    for (int n = 0; n < FRAMES; n++) CHECK(H.p1[n] == J.p1[n] && H.p2[n] == J.p2[n]);
    return 0;
}

/* ---- party vs party ---- */

#define RECORD 952 /* a format 1 party record's bytes (card/party.h): only bytes here */
static uint8_t partyA[RECORD], partyB[RECORD], partyBad[RECORD];

static void makeRecord(uint8_t* r, int seed) {
    for (int i = 0; i < RECORD; i++) r[i] = (uint8_t)(i * 31 + seed * 7 + 1);
    if (r[0] == 0xEE) r[0] = 0;
}

/* The program's check, here: a record of another length, or one whose first
 * byte is 0xEE (refused as reason 9 at place 1). */
static int checkRecord(NpSession* s, const uint8_t* r, int bytes, int* member) {
    (void)s;
    *member = -1;
    if (bytes != RECORD) return 1;
    if (r[0] == 0xEE) {
        *member = 1;
        return 9;
    }
    return 0;
}

/* The same, and only now this side's own record, made from the joiner's. */
static uint8_t partyFollowing[RECORD];
static int checkAndFollow(NpSession* s, const uint8_t* r, int bytes, int* member) {
    int reason = checkRecord(s, r, bytes, member);
    if (reason != 0) return reason;
    for (int i = 0; i < RECORD; i++) partyFollowing[i] = (uint8_t)(r[i] ^ 0x5A);
    return !npSetParty(s, partyFollowing, RECORD);
}

static void put64le(uint8_t* p, uint64_t v) {
    for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static uint64_t get64le(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--) v = v << 8 | p[i];
    return v;
}

/* The pages one by one into an assembly: in order or not, again, lost, a
 * decoy's (another record's hash, the same nonce), another nonce or length,
 * a page with other bytes. */
static int partyPages(void) {
    NpSession a;
    NpAssembly in;
    uint8_t p[NP_PACKET];
    int done = 0, pages = npPartyPages(RECORD);
    uint64_t ha = npPartyHash(partyA, RECORD), hb = npPartyHash(partyB, RECORD);
    npInit(&a, 1, "orange", 1, 'U');
    CHECK(pages == 22 && npPartyPages(0) == 0 && npPartyPages(-1) == 0 && npPartyPages(NP_PARTY_MAX) == NP_PARTY_PAGES &&
          npPartyPages(NP_PARTY_MAX + 1) == 0 && npPartyPages(1) == 1 && npPartyPages(NP_PARTY_DATA + 1) == 2);
    CHECK(ha != hb && npSetParty(&a, partyA, RECORD) && a.partyHash == ha && !npSetParty(&a, partyA, NP_PARTY_MAX + 1));
    npPutParty(p, 77, partyA, RECORD, ha, 0);
    npSeal(&a, p, NP_PARTY);
    CHECK(npValid(&a, p, NP_PACKET)); /* the new kind */
    /* last to first, each twice: done with the last one, the bytes the record's */
    memset(&in, 0, sizeof in);
    npAssemblyStart(&in, 77, ha, RECORD);
    for (int k = pages - 1; k >= 0; k--) {
        for (int again = 0; again < 2; again++) {
            npPutParty(p, 77, partyA, RECORD, ha, k);
            CHECK(npAssemblyTake(&in, p, &done));
            CHECK(done == (k == 0));
        }
    }
    CHECK(done && in.bytes == RECORD && memcmp(in.data, partyA, RECORD) == 0);
    /* one lost: not done until it comes */
    memset(&in, 0, sizeof in);
    npAssemblyStart(&in, 77, ha, RECORD);
    for (int k = 0; k < pages; k++) {
        if (k == 5) continue;
        npPutParty(p, 77, partyA, RECORD, ha, k);
        CHECK(npAssemblyTake(&in, p, &done) && !done);
    }
    npAssemblyStart(&in, 77, ha, RECORD); /* announced again: its pages kept */
    CHECK(in.got == pages - 1);
    npPutParty(p, 77, partyA, RECORD, ha, 5);
    CHECK(npAssemblyTake(&in, p, &done) && done && memcmp(in.data, partyA, RECORD) == 0);
    /* a decoy's pages between them (the same nonce, another hash): left out */
    memset(&in, 0, sizeof in);
    npAssemblyStart(&in, 77, ha, RECORD);
    for (int k = 0; k < pages; k++) {
        npPutParty(p, 77, partyB, RECORD, hb, k);
        CHECK(!npAssemblyTake(&in, p, &done) && !done);
        npPutParty(p, 77, partyA, RECORD, ha, k);
        CHECK(npAssemblyTake(&in, p, &done));
    }
    CHECK(done && memcmp(in.data, partyA, RECORD) == 0);
    /* another nonce, another length, a page past the end, another page count: left out */
    memset(&in, 0, sizeof in);
    npAssemblyStart(&in, 77, ha, RECORD);
    npPutParty(p, 78, partyA, RECORD, ha, 0);
    CHECK(!npAssemblyTake(&in, p, &done));
    npPutParty(p, 77, partyA, RECORD - 1, ha, 0);
    CHECK(!npAssemblyTake(&in, p, &done));
    npPutParty(p, 77, partyA, RECORD, ha, 0);
    p[16] = (uint8_t)pages;
    CHECK(!npAssemblyTake(&in, p, &done));
    npPutParty(p, 77, partyA, RECORD, ha, 0);
    p[17] = (uint8_t)(pages + 1);
    CHECK(!npAssemblyTake(&in, p, &done) && in.got == 0);
    /* a page with other bytes under the record's hash: the whole record again */
    for (int k = 0; k < pages; k++) {
        npPutParty(p, 77, partyA, RECORD, ha, k);
        if (k == 3) p[28 + 10] ^= 0x40;
        CHECK(npAssemblyTake(&in, p, &done) && !done);
    }
    CHECK(in.got == 0);
    for (int k = 0; k < pages; k++) {
        npPutParty(p, 77, partyA, RECORD, ha, k);
        CHECK(npAssemblyTake(&in, p, &done));
    }
    CHECK(done && memcmp(in.data, partyA, RECORD) == 0);
    /* another record announced: the pages start over; nothing announced: none taken */
    npAssemblyStart(&in, 77, hb, RECORD);
    CHECK(in.got == 0 && in.hash == hb);
    memset(&in, 0, sizeof in);
    npPutParty(p, 77, partyA, RECORD, ha, 0);
    CHECK(!npAssemblyTake(&in, p, &done));
    npAssemblyStart(&in, 77, ha, NP_PARTY_MAX + 1); /* too long: none */
    CHECK(in.bytes == 0);
    /* The record exchange's party mode and a mode outside the protocol. */
    NpTerms t, u;
    memset(&t, 0, sizeof t);
    t.delay = 3;
    t.mode = NP_MODE_PARTY;
    memset(p, 0, sizeof p);
    npPutTerms(p, &t);
    CHECK(npGetTerms(p, &u) && u.mode == NP_MODE_PARTY);
    t.mode = NP_MODE_MINIGAME + 1;
    npPutTerms(p, &t);
    CHECK(!npGetTerms(p, &u));
    return 0;
}

static void partySide(Side* d, int host, const uint8_t* record) {
    side(d, host, "orange", 42);
    d->s.partyCheck = checkRecord;
    if (record != NULL) npSetParty(&d->s, record, RECORD);
    if (host) d->s.terms.mode = NP_MODE_PARTY;
    d->frames = 30;
    settings(&d->s, host);
}

static int party(void) {
    /* each side's record to the other, with the settings and the lockstep */
    partySide(&H, 1, partyA);
    partySide(&J, 0, partyB);
    CHECK(pair(&H, &J));
    CHECK(H.connected && J.connected && H.endedAt == -1 && J.endedAt == -1);
    CHECK(J.s.terms.mode == NP_MODE_PARTY && H.s.peerPartyBytes == RECORD && J.s.peerPartyBytes == RECORD);
    CHECK(memcmp(H.s.peerParty, partyB, RECORD) == 0 && memcmp(J.s.peerParty, partyA, RECORD) == 0);
    CHECK(H.s.peerPartyHash == npPartyHash(partyB, RECORD) && J.s.peerPartyHash == npPartyHash(partyA, RECORD));
    for (int i = 0; i < 20; i++) CHECK(J.s.terms.settings[i] == i * 7);
    for (int n = 0; n < 30; n++) CHECK(H.p1[n] == J.p1[n] && H.p2[n] == J.p2[n]);

    /* lost datagrams (every third), the pages last to first and twice, and the
     * joiner's decoy record's pages between its own: the same two records */
    partySide(&H, 1, partyA);
    partySide(&J, 0, partyB);
    H.s.testDrop = J.s.testDrop = 3;
    H.s.testPartyShuffle = J.s.testPartyShuffle = 1;
    J.s.testDecoy = partyBad;
    J.s.testDecoyBytes = RECORD;
    CHECK(pair(&H, &J));
    CHECK(H.connected && J.connected && H.endedAt == -1 && J.endedAt == -1);
    CHECK(memcmp(H.s.peerParty, partyB, RECORD) == 0 && memcmp(J.s.peerParty, partyA, RECORD) == 0);

    /* the host's record set by its check, once the joiner's is here: the
     * joiner gets that one, with lost datagrams too */
    for (unsigned drop = 0; drop <= 3; drop += 3) {
        partySide(&H, 1, partyA);
        partySide(&J, 0, partyB);
        H.s.partyCheck = checkAndFollow;
        H.s.testDrop = J.s.testDrop = drop;
        CHECK(pair(&H, &J));
        CHECK(H.connected && J.connected && H.endedAt == -1 && J.endedAt == -1);
        CHECK(memcmp(partyFollowing, partyA, RECORD) != 0 && memcmp(H.s.party, partyFollowing, RECORD) == 0);
        CHECK(memcmp(J.s.peerParty, partyFollowing, RECORD) == 0 && memcmp(H.s.peerParty, partyB, RECORD) == 0);
        CHECK(J.s.peerPartyHash == npPartyHash(partyFollowing, RECORD));
    }

    /* the joiner's party refused (the check's reason and place, on both
     * sides); the host waits on and takes the next player */
    partySide(&H, 1, partyA);
    partySide(&X, 0, partyBad);
    partySide(&J, 0, partyB);
    CHECK(npOpen(&H.s, 0) && npOpen(&X.s, 0) && npOpen(&J.s, 0));
    netLoopback(&hostAddr, 0, netLocalPort(H.s.s));
    X.joinTo = J.joinTo = &hostAddr;
    X.frames = 0;
    SDL_Thread* a = SDL_CreateThread(run, "host", &H);
    SDL_Thread* x = SDL_CreateThread(run, "refused", &X);
    SDL_WaitThread(x, NULL);
    SDL_Thread* b = SDL_CreateThread(run, "join", &J);
    SDL_WaitThread(a, NULL);
    SDL_WaitThread(b, NULL);
    npClose(&H.s);
    npClose(&X.s);
    npClose(&J.s);
    CHECK(!X.connected && X.s.reason == NP_END_PARTY_REFUSED && X.s.partyReason == 9 && X.s.partyMember == 1);
    CHECK(H.notes[NP_NOTE_REFUSED_PARTY] >= 1 && H.s.partyReason == 9 && H.s.partyMember == 1);
    CHECK(H.connected && J.connected && H.endedAt == -1 && J.endedAt == -1 &&
          memcmp(H.s.peerParty, partyB, RECORD) == 0);

    /* no party brought: refused, said so */
    partySide(&H, 1, partyA);
    partySide(&J, 0, NULL);
    H.waitNs = J.waitNs = 800000000ull;
    CHECK(pair(&H, &J));
    CHECK(!J.connected && J.s.reason == NP_END_NO_PARTY && H.notes[NP_NOTE_REFUSED] >= 1);

    /* the host's party refused by the joiner: the joiner ends, and tells the
     * host, which ends with the same reason */
    partySide(&H, 1, partyBad);
    partySide(&J, 0, partyB);
    CHECK(pair(&H, &J));
    CHECK(!J.connected && J.s.reason == NP_END_PEER_PARTY && J.s.partyReason == 9 && J.s.partyMember == 1);
    CHECK(H.connected && H.endedAt >= 0 && H.s.reason == NP_END_PARTY_REFUSED && H.s.partyReason == 9 &&
          H.s.partyMember == 1);

    /* a party brought to a host that plays something else: not taken */
    partySide(&H, 1, NULL);
    partySide(&J, 0, partyB);
    H.s.terms.mode = NP_MODE_BATTLING;
    CHECK(pair(&H, &J));
    CHECK(H.connected && J.connected && H.s.peerPartyBytes == 0 && J.s.peerPartyBytes == 0 &&
          J.s.terms.mode == NP_MODE_BATTLING);

    /* a host in party vs party without a party of its own does not start */
    partySide(&H, 1, NULL);
    H.waitNs = 100000000ull;
    CHECK(npOpen(&H.s, 0));
    CHECK(!npHost(&H.s, H.waitNs) && H.s.reason == NP_END_ERROR);
    npClose(&H.s);
    return 0;
}

/* ---- older builds ---- */

static NpSession older; /* an older build's side: the same code (the same key), its packets by hand */
static NetSocket* olderSocket;
static int olderAnswers;

/* An older host (version 5): every version 5 HELLO gets a version 5 WELCOME
 * refusing it as another build, for 1.5 s. */
static int SDLCALL olderHost(void* data) {
    (void)data;
    uint64_t until = SDL_GetTicksNS() + 1500000000ull;
    while (SDL_GetTicksNS() < until) {
        uint8_t p[NP_PACKET], w[NP_PACKET] = {0};
        NetAddr from;
        if (!netWait(olderSocket, 20)) continue;
        int size = netRecv(olderSocket, &from, p, sizeof p);
        if (npOlder(&older, p, size, NP_HELLO) != 5) continue;
        memcpy(w + 8, p + 8, 8);
        memcpy(w + 16, p + 16, 8);
        w[24] = 3;
        w[25] = NP_REFUSE_BUILD;
        npSealVersion(&older, w, NP_WELCOME, 5);
        netSend(olderSocket, &from, w, NP_PACKET);
        olderAnswers++;
    }
    return 0;
}

/* An older joiner's HELLO (version `version`, its byte 64 `sender`) to the
 * host: its answer's version, or 0 for none within 400 ms. */
static int olderHello(int version, int sender, uint8_t* answer) {
    uint8_t p[NP_PACKET] = {0};
    NetAddr from;
    put64le(p + 8, 42);
    put64le(p + 16, 0x1234 + (uint64_t)version);
    p[24] = 'U';
    p[64] = (uint8_t)sender;
    npSealVersion(&older, p, NP_HELLO, version);
    netSend(olderSocket, &hostAddr, p, NP_PACKET);
    uint64_t until = SDL_GetTicksNS() + 400000000ull;
    while (SDL_GetTicksNS() < until) {
        if (!netWait(olderSocket, 20)) continue;
        int size = netRecv(olderSocket, &from, answer, NP_PACKET);
        int v = npOlder(&older, answer, size, NP_WELCOME);
        if (v != 0 && get64le(answer + 16) == 0x1234 + (uint64_t)version) return v;
    }
    return 0;
}

static int olderBuilds(void) {
    uint8_t w[NP_PACKET];
    npInit(&older, 0, "orange", 41, 'U');
    netInit();
    /* older joiners (versions 3 and 5) to a new host: "another build" in their
     * version, noted; a newer joiner's older HELLO (byte 64 its own version)
     * left; then the right player joins */
    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    H.frames = J.frames = 20;
    olderSocket = netOpen(0);
    CHECK(olderSocket != NULL && npOpen(&H.s, 0) && npOpen(&J.s, 0));
    netLoopback(&hostAddr, 0, netLocalPort(H.s.s));
    J.joinTo = &hostAddr;
    SDL_Thread* a = SDL_CreateThread(run, "host", &H);
    CHECK(olderHello(5, 0, w) == 5 && w[25] == NP_REFUSE_BUILD);
    CHECK(olderHello(3, 0, w) == 3 && w[25] == NP_REFUSE_BUILD);
    CHECK(olderHello(5, NP_VERSION, w) == 0); /* a newer joiner's: its own HELLO is the one answered */
    CHECK(olderHello(2, 0, w) == 0);          /* before the 80-byte packets: no such peer */
    SDL_Thread* b = SDL_CreateThread(run, "join", &J);
    SDL_WaitThread(a, NULL);
    SDL_WaitThread(b, NULL);
    CHECK(H.notes[NP_NOTE_REFUSED] == 2);
    CHECK(H.connected && J.connected && H.endedAt == -1 && J.endedAt == -1);
    npClose(&H.s);
    npClose(&J.s);
    /* a new joiner to an older host: refused at its first HELLO, "another version" */
    side(&J, 0, "orange", 42);
    olderAnswers = 0;
    CHECK(npOpen(&J.s, 0));
    netLoopback(&hostAddr, 0, netLocalPort(olderSocket));
    J.joinTo = &hostAddr;
    uint64_t t0 = SDL_GetTicksNS();
    SDL_Thread* o = SDL_CreateThread(olderHost, "older host", NULL);
    b = SDL_CreateThread(run, "join", &J);
    SDL_WaitThread(b, NULL);
    uint64_t took = SDL_GetTicksNS() - t0;
    SDL_WaitThread(o, NULL);
    npClose(&J.s);
    CHECK(!J.connected && J.s.reason == NP_END_REFUSED_BUILD && strstr(J.s.why, "another version") != NULL);
    CHECK(olderAnswers >= 1 && took < 1000000000ull);
    netClose(olderSocket);
    netQuit();
    return 0;
}

/* ---- a host that answers from another address than the one called ---- */

/* Whether 127.0.0.2 is an address of this system (Linux: all of 127/8 is;
 * macOS and the BSDs: 127.0.0.1 alone): a datagram sent there arrives. */
static int haveSecondLoopback(void) {
    static const char text[] = "to the second address";
    char got[sizeof text] = "";
    NetAddr to, from;
    int yes = 0;
    netInit();
    NetSocket* a = netOpen(0);
    NetSocket* b = netOpen(0);
    if (a != NULL && b != NULL && secondLoopback(&to, netLocalPort(b)) && netSend(a, &to, text, sizeof text)) {
        yes = netWait(b, 1000) && netRecv(b, &from, got, sizeof got) == (int)sizeof text &&
              memcmp(got, text, sizeof text) == 0;
    }
    netClose(a);
    netClose(b);
    netQuit();
    if (!yes) printf("netplaytest: 127.0.0.2 is not an address here: no host called there\n");
    return yes;
}

/* The host's socket takes datagrams for every address and the joiner calls
 * 127.0.0.2: the answers leave from 127.0.0.1, the address the system picks. */
static int twoAddresses(void) {
    NetAddr answering;
    if (!haveSecondLoopback()) return 0;
    callSecond = 1;
    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    H.frames = J.frames = 30;
    settings(&H.s, 1);
    settings(&J.s, 0);
    CHECK(pair(&H, &J));
    if (!J.connected) fprintf(stderr, "joiner: %s\n", J.s.why);
    CHECK(H.connected && J.connected && H.endedAt == -1 && J.endedAt == -1);
    netLoopback(&answering, 0, hostAddr.port);
    CHECK(!netAddrEqual(&hostAddr, &answering) && netAddrEqual(&J.s.peer, &answering));
    for (int i = 0; i < 20; i++) CHECK(J.s.terms.settings[i] == i * 7);
    for (int n = 0; n < 30; n++) {
        unsigned e1 = n < 3 ? 0 : input(1, (uint32_t)(n - 3)), e2 = n < 3 ? 0 : input(0, (uint32_t)(n - 3));
        CHECK(H.p1[n] == J.p1[n] && H.p2[n] == J.p2[n] && H.p1[n] == e1 && H.p2[n] == e2);
    }

    /* party vs party: the host's pages from there too */
    partySide(&H, 1, partyA);
    partySide(&J, 0, partyB);
    CHECK(pair(&H, &J));
    CHECK(H.connected && J.connected && H.endedAt == -1 && J.endedAt == -1);
    netLoopback(&answering, 0, hostAddr.port);
    CHECK(netAddrEqual(&J.s.peer, &answering));
    CHECK(H.s.peerPartyBytes == RECORD && J.s.peerPartyBytes == RECORD);
    CHECK(memcmp(H.s.peerParty, partyB, RECORD) == 0 && memcmp(J.s.peerParty, partyA, RECORD) == 0);
    for (int n = 0; n < 30; n++) CHECK(H.p1[n] == J.p1[n] && H.p2[n] == J.p2[n]);

    /* a versus battle with the host's record */
    side(&H, 1, "orange", 42);
    side(&J, 0, "orange", 42);
    versusHost(&H, 0);
    J.frames = 20;
    CHECK(npSetParty(&H.s, partyA, RECORD));
    CHECK(pair(&H, &J));
    CHECK(H.connected && J.connected && H.endedAt == -1 && J.endedAt == -1);
    netLoopback(&answering, 0, hostAddr.port);
    CHECK(netAddrEqual(&J.s.peer, &answering));
    CHECK(J.s.terms.mode == NP_MODE_VERSUS && J.s.peerPartyBytes == RECORD &&
          memcmp(J.s.peerParty, partyA, RECORD) == 0);
    callSecond = 0;

    /* an older host: its refusal, not "no answer" */
    npInit(&older, 0, "orange", 41, 'U');
    netInit();
    side(&J, 0, "orange", 42);
    olderAnswers = 0;
    olderSocket = netOpen(0);
    CHECK(olderSocket != NULL && npOpen(&J.s, 0) && secondLoopback(&hostAddr, netLocalPort(olderSocket)));
    J.joinTo = &hostAddr;
    SDL_Thread* o = SDL_CreateThread(olderHost, "older host", NULL);
    SDL_Thread* b = SDL_CreateThread(run, "join", &J);
    SDL_WaitThread(b, NULL);
    SDL_WaitThread(o, NULL);
    npClose(&J.s);
    CHECK(!J.connected && J.s.reason == NP_END_REFUSED_BUILD && strstr(J.s.why, "another version") != NULL);
    CHECK(olderAnswers >= 1);
    netClose(olderSocket);
    netQuit();
    return 0;
}

/* A host's answer by hand, from any socket: X's terms, settings and party,
 * sealed with the session's code, for a joiner with `nonce`. */
static void sealedTo(NetSocket* from, const NetAddr* to, uint8_t* p, int kind) {
    npSeal(&X.s, p, kind);
    netSend(from, to, p, NP_PACKET);
}

static void welcomeTo(NetSocket* from, const NetAddr* to, uint64_t nonce, int refuse) {
    uint8_t p[NP_PACKET] = {0};
    put64le(p + 8, X.s.compatId);
    put64le(p + 16, nonce);
    npPutTerms(p, &X.s.terms);
    p[25] = (uint8_t)refuse;
    p[38] = (uint8_t)X.s.partyBytes;
    p[39] = (uint8_t)(X.s.partyBytes >> 8);
    put64le(p + 40, X.s.partyHash);
    put64le(p + 48, J.s.partyHash);
    sealedTo(from, to, p, NP_WELCOME);
}

static void settingsTo(NetSocket* from, const NetAddr* to, uint64_t nonce) {
    uint8_t p[NP_PACKET];
    for (int i = 0; i < npPages(&X.s); i++) {
        npPutSettings(&X.s, p, i, nonce);
        sealedTo(from, to, p, NP_SETTINGS);
    }
}

static void partyTo(NetSocket* from, const NetAddr* to, uint64_t nonce) {
    uint8_t p[NP_PACKET];
    for (int i = 0; i < npPartyPages(X.s.partyBytes); i++) {
        npPutParty(p, nonce, X.s.party, X.s.partyBytes, X.s.partyHash, i);
        sealedTo(from, to, p, NP_PARTY);
    }
}

/* A party vs party joiner that calls `called`, a socket of the test's own, and
 * plays no vblanks; its address in *joiner, the by-hand host in X. */
static int byHand(NetSocket* called, NetAddr* joiner) {
    partySide(&X, 1, partyA);
    partySide(&J, 0, partyB);
    J.frames = 0;
    netLoopback(&hostAddr, 0, netLocalPort(called));
    J.joinTo = &hostAddr;
    if (!npOpen(&J.s, 0)) return 0;
    netLoopback(joiner, 0, netLocalPort(J.s.s));
    return 1;
}

/* What waits at `s`: how many HELLOs of this version and PARTY pages with
 * `nonce`; the return value counts every datagram. */
static int waiting(NetSocket* s, uint64_t nonce, int* hellos, int* pages) {
    uint8_t p[NP_PACKET];
    NetAddr from;
    int size, all = 0;
    *hellos = *pages = 0;
    while ((size = netRecv(s, &from, p, sizeof p)) >= 0) {
        all++;
        if (!npValid(&X.s, p, size)) continue;
        if (p[5] == NP_HELLO && get64le(p + 16) == nonce) ++*hellos;
        if (p[5] == NP_PARTY && get64le(p + 8) == nonce) ++*pages;
    }
    return all;
}

/* Two sockets on 127.0.0.1, so on every system: the one called and another
 * address. The packets wait at the joiner's socket before it starts. */
static int otherAddress(void) {
    NetAddr joiner, other;
    uint8_t p[NP_PACKET];
    int hellos, pages;
    netInit();
    NetSocket* called = netOpen(0);
    NetSocket* second = netOpen(0);
    CHECK(called != NULL && second != NULL);
    netLoopback(&other, 0, netLocalPort(second));

    /* sealed with the code, but another join's nonce (a refusal, a whole
     * answer, an older build's refusal), or this join's nonce in a kind that
     * is not a host's answer: nothing changes, and nothing goes there */
    CHECK(byHand(called, &joiner));
    uint64_t nonce = J.s.nonce;
    J.waitNs = 600000000ull;
    welcomeTo(second, &joiner, nonce ^ 1, NP_REFUSE_BUSY);
    welcomeTo(second, &joiner, nonce ^ 1, NP_REFUSE_NONE);
    settingsTo(second, &joiner, nonce ^ 1);
    partyTo(second, &joiner, nonce ^ 1);
    memset(p, 0, sizeof p);
    put64le(p + 16, nonce ^ 1);
    p[25] = NP_REFUSE_BUILD;
    npSealVersion(&X.s, p, NP_WELCOME, 5);
    netSend(second, &joiner, p, NP_PACKET);
    partyTo(second, &joiner, nonce);
    memset(p, 0, sizeof p);
    put64le(p + 16, nonce);
    sealedTo(second, &joiner, p, NP_HELLO);
    sealedTo(second, &joiner, p, NP_BYE);
    put64le(p + 56, nonce);
    sealedTo(second, &joiner, p, NP_INPUT);
    run(&J);
    npClose(&J.s);
    CHECK(!J.connected && J.s.reason == NP_END_NO_ANSWER && netAddrEqual(&J.s.peer, &hostAddr));
    CHECK(waiting(second, nonce, &hellos, &pages) == 0);
    CHECK(waiting(called, nonce, &hellos, &pages) > 0 && hellos >= 1 && pages >= 1);

    /* the host's answer from the address called, its party's pages from
     * another one: not taken */
    CHECK(byHand(called, &joiner));
    nonce = J.s.nonce;
    J.waitNs = 600000000ull;
    welcomeTo(called, &joiner, nonce, NP_REFUSE_NONE);
    settingsTo(called, &joiner, nonce);
    partyTo(second, &joiner, nonce);
    run(&J);
    npClose(&J.s);
    CHECK(!J.connected && J.s.reason == NP_END_NO_ANSWER && netAddrEqual(&J.s.peer, &hostAddr));
    CHECK(waiting(second, nonce, &hellos, &pages) == 0);
    waiting(called, nonce, &hellos, &pages);

    /* the whole answer from the other address, out of order: the party's pages
     * come before the joiner knows that address and are left out, a SETTINGS
     * page before the WELCOME moves it there; the next HELLO, with the
     * joiner's party, goes there, and the pages sent again complete the join */
    CHECK(byHand(called, &joiner));
    nonce = J.s.nonce;
    partyTo(second, &joiner, nonce);
    settingsTo(second, &joiner, nonce);
    welcomeTo(second, &joiner, nonce, NP_REFUSE_NONE);
    SDL_Thread* b = SDL_CreateThread(run, "join", &J);
    int heard = netWait(second, 3000);
    if (heard) partyTo(second, &joiner, nonce);
    SDL_WaitThread(b, NULL);
    npClose(&J.s);
    if (!J.connected) fprintf(stderr, "joiner: %s\n", J.s.why);
    CHECK(heard && J.connected && netAddrEqual(&J.s.peer, &other));
    CHECK(J.s.peerPartyBytes == RECORD && memcmp(J.s.peerParty, partyA, RECORD) == 0);
    for (int i = 0; i < 20; i++) CHECK(J.s.terms.settings[i] == i * 7);
    CHECK(waiting(second, nonce, &hellos, &pages) > 0 && hellos >= 1 && pages >= 1);
    CHECK(waiting(called, nonce, &hellos, &pages) > 0 && hellos >= 1); /* the first one, to the address called */

    /* a refusal from the other address is the host's too */
    CHECK(byHand(called, &joiner));
    welcomeTo(second, &joiner, J.s.nonce, NP_REFUSE_BUSY);
    run(&J);
    npClose(&J.s);
    CHECK(!J.connected && J.s.reason == NP_END_BUSY);
    netClose(called);
    netClose(second);
    netQuit();
    return 0;
}

int main(void) {
    makeRecord(partyA, 1);
    makeRecord(partyB, 2);
    makeRecord(partyBad, 3);
    partyBad[0] = 0xEE;
    if (pins() || packets() || addresses() || twoAddresses() || otherAddress() ||
        lockstep(3, 0, 0, 1) || lockstep(1, 0, haveV6(), 0) || lockstep(6, 4, 0, 1) ||
        handshake() || picks() || ends() || drops() || partyPages() || party() || olderBuilds()) {
        fprintf(stderr, "netplaytest: failed after %d checks\n", checks);
        return 1;
    }
    printf("netplaytest: %d checks, 0 failed\n", checks);
    return 0;
}
