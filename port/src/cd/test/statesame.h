#ifndef PORT_CD_TEST_STATESAME_H
#define PORT_CD_TEST_STATESAME_H

/* Two more questions for a hostile-state test (system/test/statehostile.h, included before this). */

/* What a part does with a hostile state's numbers must do nothing at all to a sound one's: the test plays on as a game
 * does and asks, at every step, whether the state of that moment goes out and in again with every byte as it was. */
static int stateSame(void (*io)(XgState*)) {
    static HostileChunk was[HOSTILE_CHUNKS];
    hostileTake(io);
    if (!hostileLoad(io, 0)) return 0;
    int count = hostileCount;
    memcpy(was, hostileSaved, sizeof was[0] * (size_t)count);
    for (int i = 0; i < count; i++) hostileSaved[i].data = NULL; /* (kept in `was`; the next take would free it) */
    hostileTake(io);
    int same = hostileCount == count;
    for (int i = 0; i < count; i++) {
        if (same &&
            (was[i].size != hostileSaved[i].size || memcmp(was[i].data, hostileSaved[i].data, was[i].size) != 0)) {
            fprintf(stderr, "a sound state's %s changed: ", was[i].tag);
            same = 0;
        }
        free(was[i].data);
    }
    return same;
}

/* n bytes of the state taken, at `off` of its chunk `tag`, made another number; what was there into `was` (NULL: not
 * kept). */
static inline void statePut(const char* tag, size_t off, const void* number, void* was, size_t n) {
    for (int i = 0; i < hostileCount; i++) {
        if (strcmp(hostileSaved[i].tag, tag) != 0 || off + n > hostileSaved[i].size) continue;
        if (was) memcpy(was, hostileSaved[i].data + off, n);
        memcpy(hostileSaved[i].data + off, number, n);
        return;
    }
    hostileStop("no such number in the state", tag);
}

/* As hostileLoad, that one number changed (up to 8 bytes) and nothing else. */
static inline int stateWith(void (*io)(XgState*), const char* tag, size_t off, const void* number, size_t n) {
    uint8_t was[8];
    if (n > sizeof was) hostileStop("too large for one number", tag);
    statePut(tag, off, number, was, n);
    int in = hostileLoad(io, 0);
    statePut(tag, off, was, NULL, n);
    hostileChanged = tag;
    return in;
}

#endif /* PORT_CD_TEST_STATESAME_H */
