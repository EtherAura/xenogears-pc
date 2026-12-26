#ifndef PORT_GPU_NOTICE_H
#define PORT_GPU_NOTICE_H

/*
 * Which corner note shows, and for how long: the part of present.c's notes
 * (gpu.h presentNotice) that decides. It has no clock, no lock and draws
 * nothing: the caller says what time it is, so that test/noticetest.c can step
 * through it.
 *
 * A note shows for a time that follows its length (noticeLength), counted from
 * the first picture it is drawn on, then its window takes NOTICE_CLOSE_NS to
 * close. There are two kinds:
 *   an answer to what the player just did (a hotkey, a state saved): it takes
 *   the place of the note showing at once, and the next one its place;
 *   one that waits its turn (the start's, a check in the background): it shows
 *   after the note showing, the oldest first, at most NOTICE_WAITING of them.
 *   An answer that comes in its time only puts it off: it shows again after
 *   that for the time it had left.
 * Before the first picture every note waits its turn: nobody pressed a key yet.
 * The same note again while it shows keeps it up (a rewind held).
 */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NOTICE_SHORTEST_NS 2000000000ull
#define NOTICE_LONGEST_NS 6000000000ull
#define NOTICE_CLOSE_NS 250000000ull
#define NOTICE_WAITING 4

typedef struct {
    char text[256], why[256]; /* the two lines, in the menu's language */
    char line[160];           /* the same in English on one line: what tells two notes apart */
    uint64_t lengthNs;        /* how long it shows, its closing not counted */
    int waits;                /* it waits its turn; 0: an answer */
    unsigned number;          /* noticePost's, for noticeEnd */
} Notice;

typedef struct {
    Notice now;             /* the one in the corner, when on */
    int on, drawn, open;    /* drawn: its time runs; open: its window was open for the one before it too */
    uint64_t openedNs;      /* when the window opened */
    uint64_t endNs;         /* when its time is over: the window closes */
    Notice next[NOTICE_WAITING + 1]; /* waiting, the oldest first (one more than may be posted: the one put off) */
    int waiting;
    int begun;              /* a picture was drawn, with a note or without */
    unsigned numbers;
    int undrawn;            /* the caller's: a note's time runs from its turn, drawn or not (a headless run, which
                             * draws only the pictures it is asked for) */
} NoticeQueue;

/* The time a note of these two lines (why NULL or "": one) shows: 2 s for a short one, 6 s at most. */
uint64_t noticeLength(const char* text, const char* why);

/* Posts n (its lengthNs 0: by its length) at the time now. */
enum { NOTICE_AGAIN, NOTICE_POSTED, NOTICE_LEFT_OUT }; /* the same as one there; new; no room to wait */
int noticePost(NoticeQueue* q, const Notice* n, uint64_t now);

/* The note to draw at the time now, or NULL: it is taken as drawn, so its time runs from the first call. */
const Notice* noticeDraw(NoticeQueue* q, uint64_t now);
/* 1 while a note shows, closes or waits to be drawn. */
int noticeThere(NoticeQueue* q, uint64_t now);
/* A picture without the corner (the extras are open): an answer's time runs there too, so that it is no news when
 * they close; one that waits its turn keeps its time. */
void noticeHidden(NoticeQueue* q, uint64_t now);
/* The note of that number is over: it closes, or no longer waits. */
void noticeEnd(NoticeQueue* q, unsigned number, uint64_t now);
/* now counts from elsewhere from here on (another drawer's clock): the note showing starts its time again. */
void noticeRestart(NoticeQueue* q, uint64_t now);

#ifdef __cplusplus
}
#endif

#endif /* PORT_GPU_NOTICE_H */
