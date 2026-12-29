/* The field hook, the story rule and their part of a state. */
#include "../savestate.c" /* the state passes and the game set aside for an extra mode */
#include "../storyend.h"
#include "test/check.h"

static int checks, failures;
static int replay, debug, online, entrance, syncs;
int portSceneReplayActive(void) { return replay; }
int portDebugMenuActive(void) { return debug; }
int netplayActive(void) { return online; }

GameState gameState;
s16 battleScriptGameStateVars[20];
s32 fieldMapNumber;
s32 getCurrentDiscNumber(void) { return 2; }
void pcFieldStoryCopy(void);
void saveStateToKernel(void) {
    syncs++;
    gameState.m231A_fieldID = fieldMapNumber;
    gameState.m1930_fieldVarsBackup[1] = entrance;
}

static XgState capture(void) {
    XgState s = {.mode = MODE_SAVE, .part = "storyend"};
    storyEndStateIo(&s);
    EXPECT(!s.failed);
    return s;
}

static int readStory(const XgState* save, int mode) {
    XgState s = {.mode = mode, .part = "storyend"};
    stateChunkBegin(&s.in, save->out, save->size);
    storyEndStateIo(&s);
    return !s.failed && s.in.pos == save->size;
}

static void checkCopy(const XgState* save, const StoryCopy* want) {
    StateChunkIter it;
    StateChunk c;
    stateChunkBegin(&it, save->out, save->size);
    while (stateChunkNext(&it, &c)) {
        if (stateChunkIs(&c, "storyend.bytes")) {
            EXPECT(want ? c.size == sizeof *want && !memcmp(c.data, want, c.size) : c.size == 0);
            return;
        }
    }
    EXPECT(0);
}

static void route(void) {
    fieldMapNumber = 712;
    pcFieldStoryCopy();
    EXPECT(syncs == 0);
    XgState outside = capture();
    checkCopy(&outside, NULL);

    memset(&gameState, 0x55, sizeof gameState);
    for (int i = 0; i < 20; i++) battleScriptGameStateVars[i] = i - 8;
    fieldMapNumber = 0x4000 | 717;
    entrance = 3;
    pcFieldStoryCopy();
    EXPECT(syncs == 1 && gameState.m1930_fieldVarsBackup[42] == 0x5555);
    StoryCopy first = {.game = gameState};
    first.game.m1930_fieldVarsBackup[42] = 3;
    memcpy(first.battleVars, battleScriptGameStateVars, sizeof first.battleVars);
    XgState fight = capture();
    checkCopy(&fight, &first);
    EXPECT(fight.size == outside.size + sizeof(GameState) + 16 * sizeof(s16));

    /* The field comes back after a fight with another entrance and rewards. */
    gameState.m1924_gold++;
    battleScriptGameStateVars[15]++;
    entrance = 7;
    pcFieldStoryCopy();
    EXPECT(syncs == 1);
    EXPECT(!storyEndRoom(2, 718));
    EXPECT(!storyEndRoom(2, 719));
    storyEndMovie(2, 719, 0);
    EXPECT(!storyEndReached());
    EXPECT(!storyEndRoom(2, 41));
    storyEndMovie(1, 41, 0);
    EXPECT(!storyEndReached());
    storyEndMovie(2, 41, 4);
    EXPECT(!storyEndReached());
    storyEndMovie(2, 41, 5);
    EXPECT(!storyEndReached());
    storyEndMovie(2, 41, 0);
    EXPECT(storyEndReached());
    XgState end = capture();
    checkCopy(&end, &first);

    /* Rewind outside 717, then enter again. Loading the fight must put
     * back its own copy and last room before the next field frame. */
    EXPECT(readStory(&outside, MODE_VERIFY) && storyEndReached());
    EXPECT(readStory(&outside, MODE_LOAD) && !storyEndReached());
    storyEndMovie(2, 41, 0);
    EXPECT(!storyEndReached());
    pcFieldStoryCopy();
    EXPECT(syncs == 2);
    EXPECT(readStory(&fight, MODE_VERIFY) && readStory(&fight, MODE_LOAD));
    pcFieldStoryCopy();
    EXPECT(syncs == 2 && !storyEndReached());
    XgState back = capture();
    checkCopy(&back, &first);
    EXPECT(!storyEndRoom(2, 41));
    storyEndMovie(2, 41, 0);
    EXPECT(storyEndReached());

    EXPECT(!storyEndRoom(2, 490) && !storyEndReached());
    EXPECT(readStory(&end, MODE_VERIFY) && !storyEndReached());
    EXPECT(readStory(&end, MODE_LOAD) && storyEndReached());

    /* A bad length must fail even if the payload has exactly that many
     * bytes and the remaining chunks are all present. */
    uint8_t payload[sizeof first + 1] = {0};
    uint64_t wrong[] = {sizeof first - 1, sizeof first + 1, UINT64_MAX};
    for (int i = 0; i < 3; i++) {
        XgState bad = {.mode = MODE_SAVE, .part = "storyend"};
        xgStateIo(&bad, "copySize", &wrong[i], sizeof wrong[i]);
        xgStateIo(&bad, "bytes", payload, wrong[i] <= sizeof payload ? wrong[i] : 0);
        int room = 717, done = 0;
        xgStateIo(&bad, "lastRoom", &room, sizeof room);
        xgStateIo(&bad, "reached", &done, sizeof done);
        EXPECT(!readStory(&bad, MODE_VERIFY) && storyEndReached());
        free(bad.out);
    }
    /* The older format ends before this part. */
    XgState old = {0};
    EXPECT(readStory(&old, MODE_VERIFY) && storyEndReached());
    EXPECT(readStory(&old, MODE_LOAD) && !storyEndReached());
    storyEndMovie(2, 41, 0);
    EXPECT(!storyEndReached());
    free(outside.out);
    free(fight.out);
    free(back.out);
    free(end.out);
}

static void rewindEntry(void) {
    /* First room of a run. Keep a rewind list just outside, then go back
     * over the threshold and enter again. The list has no live payload. */
    EXPECT(storyEndRoom(2, 717));
    EXPECT(!storyEndRoom(2, 712));
    XgState list = {.mode = MODE_LIST, .part = "storyend"};
    storyEndStateIo(&list);
    EXPECT(!list.failed && list.listCount == 4);
    StateChunkRef refs[4] = {0};
    for (int i = 0; i < list.listCount && i < 4; i++) {
        ListEntry* e = &list.list[i];
        refs[i].tag = (const char*)list.out + e->tagOff;
        refs[i].tagLen = e->tagLen;
        refs[i].data = e->data ? e->data : list.out + e->dataOff;
        refs[i].size = e->size;
    }
    EXPECT(storyEndRoom(2, 717));
    EXPECT(!storyEndRoom(2, 717));
    XgState load = {.mode = MODE_LOAD, .part = "storyend", .chunks = refs, .chunkCount = 4};
    storyEndStateIo(&load);
    EXPECT(!load.failed && load.chunk == 4);
    EXPECT(storyEndRoom(2, 717));
    free(list.out);
    free(list.list);
}

static void otherRooms(void) {
    /* Title, New Game, an unrelated room, and the right room on disc 1. */
    const int rooms[] = {490, 4, 716, 717};
    for (int i = 0; i < 4; i++) {
        EXPECT(!storyEndRoom(2, 718));
        EXPECT(storyEndRoom(2, 717));
        EXPECT(!storyEndRoom(2, 717));
        EXPECT(!storyEndRoom(2, 41));
        storyEndMovie(2, 41, 0);
        EXPECT(storyEndReached());
        EXPECT(!storyEndRoom(i == 3 ? 1 : 2, rooms[i]));
        EXPECT(!storyEndReached());
        EXPECT(!storyEndRoom(2, 41));
        storyEndMovie(2, 41, 0);
        EXPECT(!storyEndReached());
    }
}

static void excluded(void) {
    uint8_t marker;
    EXPECT(storyEndRoom(2, 717));
    EXPECT(!storyEndRoom(2, 41));
    for (int done = 0; done <= 1; done++) {
        for (int i = 0; i < 4; i++) {
            replay = i == 0;
            online = i == 1;
            kept.body = i == 2 ? &marker : NULL;
            debug = i == 3;
            storyEndMovie(2, 41, 0);
            EXPECT(!storyEndReached());
            replay = debug = online = 0;
            kept.body = NULL;
            EXPECT(storyEndReached() == done);
        }
        storyEndMovie(2, 41, 0);
        EXPECT(storyEndReached());
    }
}

int main(void) {
    route();
    rewindEntry();
    otherRooms();
    excluded();
    printf("storyendtest: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
