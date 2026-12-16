/* Netplay's SETTINGS and WELCOME decoders (netplay_core.c npGetSettings,
 * npGetTerms) against a peer's bad bytes, without a socket: a page index
 * past the pages, another page count, a value below its range, and terms out
 * of range are refused, and a refused packet leaves the session's terms (and
 * the page it reports) exactly as they were: a page's values are stored only
 * once every one of them has passed. One good page is still taken. */
#include <stdio.h>
#include <string.h>

#include "system/netplay_core.h"

static int checks;
#include "test/check.h"

#define COUNT 20 /* settings: two pages (18 and 2) */

/* setting i within i+1..i*10+20; the host's value i*2+1 (in range) */
static void settings(NpSession* s, int host) {
    s->settingsCount = COUNT;
    for (int i = 0; i < COUNT; i++) {
        s->settingsLo[i] = (uint16_t)(i + 1);
        s->settingsHi[i] = (uint16_t)(i * 10 + 20);
        s->terms.settings[i] = (uint16_t)(host ? i * 2 + 1 : 0);
    }
}

/* the terms and page before a call, to compare with after it */
static void prefill(NpTerms* t, int* page) {
    memset(t, 0xA5, sizeof *t);
    *page = -7;
}

/* npGetSettings refuses p and leaves t and *page as they were */
static int refused(const NpSession* s, const uint8_t* p) {
    NpTerms t, before;
    int page, pageBefore;
    prefill(&t, &page);
    memcpy(&before, &t, sizeof t);
    pageBefore = page;
    CHECK(!npGetSettings(s, p, &t, &page));
    CHECK(memcmp(&t, &before, sizeof t) == 0);
    CHECK(page == pageBefore);
    return 0;
}

static void put16(uint8_t* p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static int settingsPages(void) {
    NpSession a, b;
    npInit(&a, 1, "orange", 1, 'U');
    npInit(&b, 0, "orange", 1, 'U');
    settings(&a, 1);
    settings(&b, 0);
    CHECK(npPages(&a) == 2 && npPages(&b) == 2);
    uint8_t p[NP_PACKET];

    /* a page index equal to the pages (p[16] == npPages) */
    npPutSettings(&a, p, 0, 77);
    p[16] = (uint8_t)npPages(&b);
    if (refused(&b, p)) return 1;
    p[16] = 255;
    if (refused(&b, p)) return 1;

    /* another page count (p[17] != npPages) */
    npPutSettings(&a, p, 0, 77);
    p[17] = (uint8_t)(npPages(&b) + 1);
    if (refused(&b, p)) return 1;
    p[17] = (uint8_t)(npPages(&b) - 1);
    if (refused(&b, p)) return 1;

    /* a value one below its range: the page's last (17), all before it good */
    npPutSettings(&a, p, 0, 77);
    put16(p + 20 + 2 * 17, (uint16_t)(b.settingsLo[17] - 1));
    if (refused(&b, p)) return 1;
    /* page 1's second (setting 19), after a good one */
    npPutSettings(&a, p, 1, 77);
    put16(p + 20 + 2 * 1, (uint16_t)(b.settingsLo[19] - 1));
    if (refused(&b, p)) return 1;
    /* one above, the same way */
    npPutSettings(&a, p, 0, 77);
    put16(p + 20 + 2 * 17, (uint16_t)(b.settingsHi[17] + 1));
    if (refused(&b, p)) return 1;

    /* the ranges' ends are in */
    npPutSettings(&a, p, 1, 77);
    put16(p + 20, b.settingsLo[18]);
    put16(p + 22, b.settingsHi[19]);
    NpTerms t, before;
    int page;
    prefill(&t, &page);
    memcpy(&before, &t, sizeof t);
    CHECK(npGetSettings(&b, p, &t, &page) && page == 1);
    CHECK(t.settings[18] == b.settingsLo[18] && t.settings[19] == b.settingsHi[19]);

    /* one good page: its values stored, nothing else touched */
    npPutSettings(&a, p, 0, 77);
    prefill(&t, &page);
    memcpy(&before, &t, sizeof t);
    CHECK(npGetSettings(&b, p, &t, &page) && page == 0);
    for (int i = 0; i < NP_PAGE; i++) {
        CHECK(t.settings[i] == a.terms.settings[i]);
        before.settings[i] = a.terms.settings[i];
    }
    CHECK(memcmp(&t, &before, sizeof t) == 0);
    return 0;
}

/* npGetTerms refuses p and leaves t as it was */
static int termsRefused(const uint8_t* p) {
    NpTerms t, before;
    int page;
    prefill(&t, &page);
    memcpy(&before, &t, sizeof t);
    CHECK(!npGetTerms(p, &t));
    CHECK(memcmp(&t, &before, sizeof t) == 0);
    return 0;
}

static int terms(void) {
    uint8_t p[NP_PACKET];
    NpTerms v;
    memset(&v, 0, sizeof v);
    v.delay = 4;
    v.progress = 500;
    v.mode = NP_MODE_VERSUS;
    v.table = NP_TABLES - 1;
    v.config = 3;
    v.party[0] = 1;
    v.party[1] = 2;
    v.party[2] = 255;
    memset(p, 0, sizeof p);
    npPutTerms(p, &v);
    NpTerms got;
    memset(&got, 0, sizeof got);
    CHECK(npGetTerms(p, &got) && got.delay == 4 && got.progress == 500 && got.mode == NP_MODE_VERSUS &&
          got.table == NP_TABLES - 1 && got.config == 3 && got.party[0] == 1 && got.party[1] == 2 &&
          got.party[2] == 255);

    NpTerms w = v;
    w.delay = 0; /* no delay */
    npPutTerms(p, &w);
    if (termsRefused(p)) return 1;
    w = v;
    w.table = NP_TABLES; /* a versus table past the last */
    npPutTerms(p, &w);
    if (termsRefused(p)) return 1;
    return 0;
}

int main(void) {
    if (settingsPages() || terms()) {
        fprintf(stderr, "netplay_packettest: failed after %d checks\n", checks);
        return 1;
    }
    printf("netplay_packettest: %d checks, 0 failed\n", checks);
    return 0;
}
