/* The last playable entrance and the end of the story. Both outlive the
 * field module, which starts afresh after a battle in the same room. */
#include "storyend.h"
#include "savestate.h"

extern int portSceneReplayActive(void) __attribute__((weak));
extern int portDebugMenuActive(void) __attribute__((weak));
extern int netplayActive(void) __attribute__((weak));
extern int stateKept(void) __attribute__((weak));

enum { LAST_BOSSES = 717, ENDING = 41 };

static StoryCopy beforeFights;
static int haveCopy;
static int lastRoom;
static int reached;

static int playingStory(void) {
    return !(portSceneReplayActive && portSceneReplayActive()) &&
           !(portDebugMenuActive && portDebugMenuActive()) &&
           !(netplayActive && netplayActive()) && !(stateKept && stateKept());
}

StoryCopy* storyEndRoom(int disc, int room) {
    int previous = lastRoom;
    lastRoom = disc == 2 ? room : 0;
    if (lastRoom == previous) return NULL;
    if (lastRoom == 718 || lastRoom == 719 || lastRoom == ENDING) return NULL;

    reached = 0;
    haveCopy = lastRoom == LAST_BOSSES && playingStory();
    if (!haveCopy) return NULL;
    fprintf(stderr, "story: keeping the entrance to room 717 before the last battles\n");
    return &beforeFights;
}

void storyEndMovie(int disc, int room, int movie) {
    if (disc == 2 && room == ENDING && movie == 0 && haveCopy && !reached && playingStory()) {
        reached = 1;
        fprintf(stderr, "story: the last movie in room 41 has ended\n");
    }
}

int storyEndReached(void) {
    return reached && haveCopy && playingStory();
}

void storyEndStateIo(XgState* s) {
    /* Older states end before this part. VERIFY must leave the live game alone. */
    if (xgStateAtEnd(s)) {
        if (xgStateLoading(s)) haveCopy = lastRoom = reached = 0;
        return;
    }
    size_t n = xgStateLen(s, "copySize", haveCopy ? sizeof beforeFights : 0);
    if (n != 0 && n != sizeof beforeFights) {
        xgStateRefuse(s, "copySize");
        return;
    }
    /* A raw chunk even when empty: portable conversion takes its size from
     * the saved game. The copy contains only the game's fixed-width data. */
    xgStateIo(s, "bytes", &beforeFights, n);
    XG_STATE_VAR(s, lastRoom);
    XG_STATE_VAR(s, reached);
    if (xgStateLoading(s)) {
        haveCopy = n != 0;
        reached = haveCopy && reached == 1;
    }
}
