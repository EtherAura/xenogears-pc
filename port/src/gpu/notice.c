/* Which corner note shows, and for how long (notice.h). */

#include <string.h>

#include "notice.h"

#define SECOND_NS 1000000000ull
#define LETTERS_A_SECOND 15 /* read at ease, as subtitles are timed */

/* The letters of a UTF-8 text; one from U+3000 on (kana, Chinese characters) takes the time of two. */
static unsigned letters(const char* s) {
    unsigned n = 0;
    for (; s != NULL && *s != '\0'; s++) {
        unsigned char c = (unsigned char)*s;
        if ((c & 0xC0) != 0x80) {
            n += c >= 0xE3 ? 2 : 1;
        }
    }
    return n;
}

uint64_t noticeLength(const char* text, const char* why) {
    /* A second to see that it is there, then its letters. */
    uint64_t ns = SECOND_NS + (letters(text) + letters(why)) * SECOND_NS / LETTERS_A_SECOND;
    return ns < NOTICE_SHORTEST_NS ? NOTICE_SHORTEST_NS : ns > NOTICE_LONGEST_NS ? NOTICE_LONGEST_NS : ns;
}

static void start(NoticeQueue* q, uint64_t now) {
    if (!q->open) {
        q->open = 1;
        q->openedNs = now;
    }
    q->drawn = 1;
    q->endNs = now + q->now.lengthNs;
}

static void removeWaiting(NoticeQueue* q, int i) {
    q->waiting--;
    memmove(&q->next[i], &q->next[i + 1], (size_t)(q->waiting - i) * sizeof q->next[0]);
}

/* The note showing is gone at the time now: the oldest waiting one, if any, has its turn. */
static void turn(NoticeQueue* q, uint64_t now) {
    q->on = q->drawn = q->open = 0;
    if (q->waiting > 0) {
        q->now = q->next[0];
        removeWaiting(q, 0);
        q->on = 1;
        if (q->undrawn) {
            start(q, now);
        }
    }
}

static void pass(NoticeQueue* q, uint64_t now) {
    while (q->on && q->drawn && now >= q->endNs + NOTICE_CLOSE_NS) {
        turn(q, q->endNs + NOTICE_CLOSE_NS);
    }
}

int noticePost(NoticeQueue* q, const Notice* n, uint64_t now) {
    pass(q, now);
    Notice posted = *n;
    if (posted.lengthNs == 0) {
        posted.lengthNs = noticeLength(posted.text, posted.why);
    }
    int closing = q->on && q->drawn && now >= q->endNs;
    int up = q->on && !closing;
    if (up && strcmp(q->now.line, posted.line) == 0) {
        if (q->drawn && now + posted.lengthNs > q->endNs) {
            q->endNs = now + posted.lengthNs;
        }
        return NOTICE_AGAIN;
    }
    posted.number = ++q->numbers;
    if (!q->begun && !q->undrawn) {
        posted.waits = 1;
    }
    if (posted.waits && q->on) {
        for (int i = 0; i < q->waiting; i++) {
            if (strcmp(q->next[i].line, posted.line) == 0) {
                return NOTICE_AGAIN;
            }
        }
        if (q->waiting >= NOTICE_WAITING) {
            return NOTICE_LEFT_OUT;
        }
        q->next[q->waiting++] = posted;
        return NOTICE_POSTED;
    }
    if (up && q->now.waits) {
        /* Put off by an answer: again after it, unless it was as good as over. */
        uint64_t left = q->drawn ? q->endNs - now : q->now.lengthNs;
        if (left >= SECOND_NS) {
            q->now.lengthNs = left < NOTICE_SHORTEST_NS ? NOTICE_SHORTEST_NS : left;
            memmove(&q->next[1], &q->next[0], (size_t)q->waiting * sizeof q->next[0]);
            q->next[0] = q->now;
            q->waiting++;
        }
    }
    q->now = posted;
    q->on = 1;
    q->drawn = 0;
    if (!up) {
        q->open = 0;
    }
    if (q->undrawn) {
        start(q, now);
    }
    return NOTICE_POSTED;
}

const Notice* noticeDraw(NoticeQueue* q, uint64_t now) {
    q->begun = 1;
    pass(q, now);
    if (!q->on) {
        return NULL;
    }
    if (!q->drawn) {
        start(q, now);
    }
    return &q->now;
}

int noticeThere(NoticeQueue* q, uint64_t now) {
    pass(q, now);
    return q->on;
}

void noticeHidden(NoticeQueue* q, uint64_t now) {
    pass(q, now);
    if (q->on && !q->drawn && !q->now.waits) {
        start(q, now);
    }
}

void noticeEnd(NoticeQueue* q, unsigned number, uint64_t now) {
    pass(q, now);
    for (int i = 0; i < q->waiting; i++) {
        if (q->next[i].number == number) {
            removeWaiting(q, i);
            return;
        }
    }
    if (q->on && q->now.number == number) {
        if (!q->drawn) {
            turn(q, now);
        } else if (now < q->endNs) {
            q->endNs = now;
        }
    }
}

void noticeRestart(NoticeQueue* q, uint64_t now) {
    q->drawn = q->open = 0;
    if (q->on && q->undrawn) {
        start(q, now);
    }
}
