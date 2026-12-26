/*
 * The corner notes' time and order (gpu/notice.h), on a clock the test steps:
 * the time follows the length and runs from the first picture drawn, notes wait
 * their turn and none is lost, and an answer to a key never waits.
 */
#include "gpu/notice.h"
#include <stdio.h>
#include <string.h>
static int checks, failures;
#include "test/check.h"

#define MS 1000000ull
#define FRAME (1000000000ull / 60)

static NoticeQueue q;

static int post(int waits, int ms, const char* text, uint64_t now) {
    Notice n = {.waits = waits, .lengthNs = ms * MS};
    snprintf(n.text, sizeof n.text, "%s", text);
    snprintf(n.line, sizeof n.line, "%s", text);
    return noticePost(&q, &n, now);
}

static const char* drawn(uint64_t now) {
    const Notice* n = noticeDraw(&q, now);
    return n != NULL ? n->line : "";
}

/* A run before its first picture, and one with pictures (every note but the start's). */
static void starting(void) { memset(&q, 0, sizeof q); }
static void running(void) {
    starting();
    drawn(0);
}

/* A picture 60 times a second from `from` until nothing shows: each note in the order it showed, with how long its
 * window stood open and whole, in ms. */
static struct {
    char line[160];
    int ms;
} seen[16];
static int seenCount;
static uint64_t watch(uint64_t from) {
    uint64_t now = from;
    seenCount = 0;
    for (const char* line; (line = drawn(now))[0] != '\0' && now < from + 120000 * MS; now += FRAME) {
        if (now >= q.endNs) continue; /* closing */
        if (seenCount == 0 || strcmp(seen[seenCount - 1].line, line) != 0) {
            if (seenCount == 16) break;
            snprintf(seen[seenCount].line, sizeof seen[0].line, "%s", line);
            seen[seenCount++].ms = 0;
        }
        seen[seenCount - 1].ms += 1000 / 60 + 1; /* a frame, rounded up */
    }
    return now;
}

/* Shown for ms, to a few pictures. */
static int about(int i, const char* line, int ms) {
    return i < seenCount && strcmp(seen[i].line, line) == 0 && seen[i].ms >= ms - 34 && seen[i].ms <= ms + 34 + ms / 40;
}

static void lengths(void) {
    EXPECT(noticeLength("Saved", NULL) == 2000 * MS);
    EXPECT(noticeLength("Saved to slot 1", "") == 2000 * MS);
    EXPECT(noticeLength("123456789012345678901234567890", NULL) == 3000 * MS); /* 30 letters: 1 s and 2 s */
    EXPECT(noticeLength("123456789012345", "123456789012345") == 3000 * MS);   /* the second line counts too */
    EXPECT(noticeLength("The portable folder cannot be used", "Settings and saves are in the usual folder, not there") ==
           6000 * MS);
    /* Ten kana and Chinese characters as twenty letters; an accented letter is one. */
    EXPECT(noticeLength("\xe8\xa8\xad\xe5\xae\x9a\xe3\x82\x92\xe9\x96\x8b\xe3\x81\x8f\xe8\xa8\xad\xe5\xae\x9a\xe3\x82\x92"
                        "\xe9\x96\x8b\xe3\x81\x8f", "1234567890") == 3000 * MS);
    EXPECT(noticeLength("\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9", NULL) ==
           2000 * MS);
}

/* The start's notes: posted long before the first picture, each there for its whole time, one after the other. */
static void start(void) {
    starting();
    EXPECT(!noticeThere(&q, 0));
    EXPECT(post(1, 0, "Playing a mod", 0) == NOTICE_POSTED);
    EXPECT(post(1, 0, "The portable folder cannot be used", 1) == NOTICE_POSTED); /* 34 letters: 3.27 s */
    EXPECT(post(1, 8000, "F1: settings", 2) == NOTICE_POSTED);
    EXPECT(noticeThere(&q, 20000 * MS)); /* asked, not drawn: its time does not run */
    uint64_t end = watch(30000 * MS);
    EXPECT(seenCount == 3);
    EXPECT(about(0, "Playing a mod", 2000));
    EXPECT(about(1, "The portable folder cannot be used", 3267));
    EXPECT(about(2, "F1: settings", 8000)); /* a time of its own */
    EXPECT(end > (30000 + 2000 + 3267 + 8000 + 3 * 250) * MS && end < (30000 + 2000 + 3267 + 8000 + 3 * 250 + 100) * MS);
    EXPECT(!noticeThere(&q, end));

    /* Before the first picture one posted as an answer waits too: nothing is lost. A picture without a note is one. */
    starting();
    post(1, 0, "Playing a mod", 0);
    post(0, 0, "The last run ended in a crash", 0);
    post(0, 0, "Loaded slot 1", 0);
    watch(1000 * MS);
    EXPECT(seenCount == 3 && about(0, "Playing a mod", 2000) && about(1, "The last run ended in a crash", 2933) &&
           about(2, "Loaded slot 1", 2000));
    running();
    post(0, 0, "Fullscreen", 1000 * MS);
    post(0, 0, "Windowed", 1000 * MS); /* both before a picture: only the last is true */
    watch(1000 * MS);
    EXPECT(seenCount == 1 && about(0, "Windowed", 2000));
}

/* Four wait behind the one showing, the oldest first; the same one twice waits once; one more is left out. */
static void waiting(void) {
    running();
    EXPECT(post(1, 0, "one", 0) == NOTICE_POSTED);
    EXPECT(strcmp(drawn(0), "one") == 0);
    EXPECT(post(1, 0, "two", 100 * MS) == NOTICE_POSTED);
    EXPECT(post(1, 0, "three", 100 * MS) == NOTICE_POSTED);
    EXPECT(post(1, 0, "two", 100 * MS) == NOTICE_AGAIN);
    EXPECT(post(1, 0, "four", 100 * MS) == NOTICE_POSTED);
    EXPECT(post(1, 0, "five", 100 * MS) == NOTICE_POSTED);
    EXPECT(post(1, 0, "six", 100 * MS) == NOTICE_LEFT_OUT);
    EXPECT(strcmp(drawn(100 * MS), "one") == 0);
    watch(200 * MS);
    EXPECT(seenCount == 5 && about(1, "two", 2000) && about(2, "three", 2000) && about(3, "four", 2000) &&
           about(4, "five", 2000));
}

/* An answer to a key shows at once and hides nothing for good: what it put off comes after it. */
static void answers(void) {
    running();
    post(1, 6000, "The last run ended in a crash", 0);
    post(1, 0, "Updated", 0);
    EXPECT(strcmp(drawn(0), "The last run ended in a crash") == 0);
    uint64_t opened = q.openedNs;
    EXPECT(post(0, 0, "Filter: Linear", 1000 * MS) == NOTICE_POSTED);
    EXPECT(strcmp(drawn(1000 * MS), "Filter: Linear") == 0);
    EXPECT(q.openedNs == opened); /* the window stays open, its text changes */
    /* The next answer takes the place of the first, which is gone. */
    EXPECT(post(0, 0, "Filter: Sharp", 1500 * MS) == NOTICE_POSTED);
    watch(1500 * MS);
    EXPECT(seenCount == 3);
    EXPECT(about(0, "Filter: Sharp", 2000));
    EXPECT(about(1, "The last run ended in a crash", 5000)); /* the time it had left */
    EXPECT(about(2, "Updated", 2000));

    /* One not drawn yet comes whole, before the others; one as good as over does not come back. */
    running();
    post(1, 0, "Playing a mod", 0);
    post(1, 0, "Updated", 0);
    post(0, 0, "Fullscreen", 0);
    watch(0);
    EXPECT(seenCount == 3 && about(0, "Fullscreen", 2000) && about(1, "Playing a mod", 2000) && about(2, "Updated", 2000));
    running();
    post(1, 0, "Playing a mod", 0);
    drawn(0);
    post(0, 0, "Fullscreen", 1500 * MS);
    watch(1500 * MS);
    EXPECT(seenCount == 1 && about(0, "Fullscreen", 2000));

    /* With four waiting, the one put off has room too. */
    running();
    post(1, 0, "one", 0), post(1, 0, "two", 0), post(1, 0, "three", 0), post(1, 0, "four", 0), post(1, 0, "five", 0);
    drawn(0);
    post(0, 0, "Windowed", 0);
    EXPECT(post(1, 0, "six", 0) == NOTICE_LEFT_OUT);
    watch(0);
    EXPECT(seenCount == 6 && about(0, "Windowed", 2000) && about(1, "one", 2000) && about(2, "two", 2000) &&
           about(5, "five", 2000));

    /* A note that comes by itself waits for an answer's end. */
    running();
    post(0, 0, "Saved to slot 1", 0);
    drawn(0);
    EXPECT(post(1, 0, "Updated", 100 * MS) == NOTICE_POSTED);
    EXPECT(strcmp(drawn(100 * MS), "Saved to slot 1") == 0);
    watch(100 * MS);
    EXPECT(seenCount == 2 && about(0, "Saved to slot 1", 1900) && about(1, "Updated", 2000));

    /* One posted while the window closes opens it again. */
    running();
    post(0, 0, "Fullscreen", 0);
    drawn(0);
    EXPECT(strcmp(drawn(2100 * MS), "Fullscreen") == 0 && q.endNs == 2000 * MS); /* closing */
    post(0, 0, "Windowed", 2100 * MS);
    EXPECT(strcmp(drawn(2110 * MS), "Windowed") == 0 && q.openedNs == 2110 * MS && q.endNs == 4110 * MS);
}

/* A rewind held posts its note at every picture: it stays up, one note, and goes 2 s after the last. */
static void held(void) {
    running();
    post(1, 0, "Updated", 0);
    int posted = 0;
    uint64_t now = 0;
    for (; now < 10000 * MS; now += FRAME) {
        posted += post(0, 0, "Rewinding", now) == NOTICE_POSTED;
        EXPECT(strcmp(drawn(now), "Rewinding") == 0);
    }
    EXPECT(posted == 1 && q.openedNs == 0);
    watch(now);
    EXPECT(seenCount == 2 && about(0, "Rewinding", 2000) && about(1, "Updated", 2000));
}

/* Taken back once it is of no use: it closes, or never shows. */
static void ended(void) {
    running();
    post(1, 8000, "F1: settings", 0);
    unsigned number = q.numbers;
    post(1, 0, "Updated", 0);
    drawn(0);
    noticeEnd(&q, number, 1000 * MS);
    EXPECT(strcmp(drawn(1100 * MS), "F1: settings") == 0 && q.endNs == 1000 * MS); /* closing */
    watch(1200 * MS);
    EXPECT(seenCount == 1 && about(0, "Updated", 2000));

    running();
    post(1, 0, "Updated", 0);
    post(1, 8000, "F1: settings", 0);
    number = q.numbers;
    post(1, 0, "one more", 0);
    drawn(0);
    noticeEnd(&q, number, 0);
    watch(0);
    EXPECT(seenCount == 2 && about(0, "Updated", 2000) && about(1, "one more", 2000));

    running(); /* not drawn yet */
    post(1, 8000, "F1: settings", 0);
    noticeEnd(&q, q.numbers, 0);
    EXPECT(!noticeThere(&q, 0));
    noticeEnd(&q, 1, 0); /* gone already */
    EXPECT(!noticeThere(&q, 0));
}

/* The extras cover the corner: an answer's time passes there, one that waits its turn still comes after them. */
static void hidden(void) {
    for (int waits = 0; waits <= 1; waits++) {
        running();
        post(waits, 0, "Fullscreen", 0);
        for (uint64_t now = 0; now < 3000 * MS; now += FRAME) noticeHidden(&q, now);
        watch(3000 * MS);
        EXPECT(seenCount == waits && (!waits || about(0, "Fullscreen", 2000)));
    }
}

/* A headless run draws only the pictures it dumps: its notes' time runs from their turn. */
static void undrawn(void) {
    starting();
    q.undrawn = 1;
    post(1, 0, "Playing a mod", 1000 * MS);
    post(1, 0, "Updated", 1000 * MS);
    EXPECT(strcmp(drawn(2900 * MS), "Playing a mod") == 0 && q.endNs == 3000 * MS);
    EXPECT(strcmp(drawn(3300 * MS), "Updated") == 0 && q.endNs == 5250 * MS);
    EXPECT(!noticeThere(&q, 5500 * MS));
    post(1, 0, "Playing a mod", 10000 * MS);
    post(1, 0, "Updated", 10000 * MS);
    EXPECT(drawn(25000 * MS)[0] == '\0'); /* a dump long after shows neither */
}

/* Another drawer, another clock: the note showing has its whole time again. */
static void restarted(void) {
    starting();
    post(1, 0, "Playing a mod", 0);
    drawn(1000 * MS);
    noticeRestart(&q, 5 * MS);
    watch(40 * MS);
    EXPECT(seenCount == 1 && about(0, "Playing a mod", 2000));
}

int main(void) {
    lengths();
    start();
    waiting();
    answers();
    held();
    ended();
    hidden();
    undrawn();
    restarted();
    if (failures) {
        fprintf(stderr, "noticetest: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("noticetest: %d checks passed\n", checks);
    return 0;
}
