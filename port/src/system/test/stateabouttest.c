/* The description needs just a state's first 256 bytes. No game or disc. */
#include "system/stateabout.h"
#include "monocypher.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "stateabouttest:%d: %s failed\n", __LINE__, #expr); \
        failures++; \
    } \
} while (0)

static const StateAbout first = {.room = 1023, .step = 123, .party = {0, -1, 10}, .level = {14, 0, 99}};
static const char written[] = "format=1\nroom=1023\nstep=123\nparty=0:14,-,10:99\n";

static int contents(const char* path, const char* expected) {
    size_t n;
    char* text = SDL_LoadFile(path, &n);
    int same = text && n == strlen(expected) && !memcmp(text, expected, n);
    SDL_free(text);
    return same;
}

static void checkBad(const char* dir, uint64_t key, const char* path, const char* data, size_t size) {
    CHECK(SDL_SaveFile(path, data, size));
    StateAbout got = first;
    CHECK(!stateAboutRead(dir, key, &got));
    CHECK(got.step == -1 && got.room == -1);
    for (int i = 0; i < 3; i++) CHECK(got.party[i] == -1 && got.level[i] == 0);
}

static void checkReader(const char* dir, const char* path, const uint8_t* header) {
    /* The name is the prefix of the full digest in byte order. The file
     * has a byte after the header which must not go into that digest. */
    uint8_t digest[64];
    crypto_blake2b(digest, sizeof digest, header, 256);
    char hex[17], text[1200];
    for (int i = 0; i < 8; i++) snprintf(hex + 2 * i, 3, "%02x", digest[i]);
    snprintf(text, sizeof text, "%s/about/%s.txt", dir, hex);
    uint64_t key = stateAboutKey(header);
    StateAbout got;
    CHECK(!stateAboutRead(dir, key, &got));
    /* An external replacement between publication and description cannot
     * redirect these facts to a different state. */
    uint8_t other[256] = {42};
    CHECK(SDL_SaveFile(path, other, sizeof other));
    CHECK(stateAboutWrite(dir, path, key, &first));
    CHECK(!stateAboutRead(dir, stateAboutKey(other), &got));
    CHECK(contents(text, written));
    CHECK(stateAboutRead(dir, key, &got));
    CHECK(got.room == first.room && got.step == first.step);
    CHECK(!memcmp(got.party, first.party, sizeof got.party) && !memcmp(got.level, first.level, sizeof got.level));

    const char future[] = "format=1\r\nname=旅=100%\r\nparty=-,-,-\nstep=0\nroom=0\nother=two\n";
    CHECK(SDL_SaveFile(text, future, sizeof future - 1));
    CHECK(stateAboutRead(dir, key, &got) && got.room == 0 && got.step == 0);
    for (int i = 0; i < 3; i++) CHECK(got.party[i] == -1 && got.level[i] == 0);
    StateAbout next = {.room = -1, .step = 65534, .party = {7, 1, 3}, .level = {1, 9, 30}};
    CHECK(stateAboutWrite(dir, path, key, &next));
    CHECK(contents(text, "format=1\nroom=world\nstep=65534\nparty=7:1,1:9,3:30\nname=旅=100%\r\nother=two\n"));
    CHECK(stateAboutRead(dir, key, &got) && got.room == -1 && got.step == 65534);
    CHECK(!memcmp(got.party, next.party, sizeof got.party) && !memcmp(got.level, next.level, sizeof got.level));

    /* Every cut, even one just before the last newline, yields no partial facts. */
    for (size_t n = 0; n < sizeof written - 1; n++) checkBad(dir, key, text, written, n);
    const char* bad[] = {
        "format=2\nroom=0\nstep=0\nparty=-,-,-\n",
        "room=0\nformat=1\nstep=0\nparty=-,-,-\n",
        "format=1\nroom=1024\nstep=0\nparty=-,-,-\n",
        "format=1\nroom=-1\nstep=0\nparty=-,-,-\n",
        "format=1\nroom=0\nstep=65535\nparty=-,-,-\n",
        "format=1\nroom=0\nstep=99999999999999999999999999\nparty=-,-,-\n",
        "format=1\nroom=0\nstep=3x\nparty=-,-,-\n",
        "format=1\nroom=0\nstep=%n\nparty=-,-,-\n",
        "format=1\nroom=0\nstep=3\nparty=-,11:2,-\n",
        "format=1\nroom=0\nstep=3\nparty=2:100,-,-\n",
        "format=1\nroom=0\nstep=3\nparty=-,-,10:0\n",
        "format=1\nroom=0\nstep=3\nparty=1:4,2:3\n",
        "format=1\nroom=0\nstep=3\nparty=-,-,-,-\n",
        "format=1\nroom=0\nstep=3\nparty=-,-,-\nstep=4\n",
        "format=1\nroom=0\nstep=3\nparty=-,-,-\nname=\xff\n",
    };
    for (size_t i = 0; i < SDL_arraysize(bad); i++) checkBad(dir, key, text, bad[i], strlen(bad[i]));
    checkBad(dir, key, text, written, sizeof written); /* embedded NUL */
    char line[600];
    size_t start = (size_t)snprintf(line, sizeof line, "%sx=", written);
    memset(line + start, 'a', sizeof line - start - 1);
    line[sizeof line - 1] = '\n';
    checkBad(dir, key, text, line, sizeof line);
    size_t mb = 1024 * 1024;
    char* large = malloc(mb);
    CHECK(large != NULL);
    if (large != NULL) {
        /* Both the whole file and its first 4096 bytes are complete lines. */
        size_t n = (size_t)snprintf(large, mb, "%snote=", written);
        memset(large + n, 'x', 63 - n);
        large[63] = '\n';
        for (size_t i = 64; i < mb; i += 4) memcpy(large + i, "x=1\n", 4);
        CHECK(SDL_SaveFile(text, large, 4096));
        CHECK(stateAboutRead(dir, key, &got) && got.step == first.step);
        checkBad(dir, key, text, large, mb);
        free(large);
    }
    CHECK(SDL_RemovePath(text));
}

static void checkSweep(const char* dir) {
    const char* states[] = {"slot1.xgs", "slot1.replaced.xgs", "undo.xgs", "slot2.xgs.new",
                            "slot2.replaced.xgs.aside", "copy.xgs", "deleted.xgs"};
    const char* foreign[] = {"notes.txt", "0123456789abcdeZ.txt", "0123456789abcdef.txt.tmp",
                             "0123456789abcde.txt", "0123456789abcdef0.txt"};
    char path[1200], kept[1200];
    uint64_t keys[SDL_arraysize(states)];
    for (size_t i = 0; i < SDL_arraysize(states); i++) {
        uint8_t header[256] = {0};
        header[255] = (uint8_t)i;
        keys[i] = stateAboutKey(header);
        snprintf(path, sizeof path, "%s/%s", dir, states[i]);
        CHECK(SDL_SaveFile(path, header, sizeof header));
        CHECK(stateAboutWrite(dir, path, keys[i], &first));
    }
    CHECK(SDL_RemovePath(path)); /* deleted.xgs */
    for (size_t i = 0; i < SDL_arraysize(foreign); i++) {
        snprintf(kept, sizeof kept, "%s/about/%s", dir, foreign[i]);
        CHECK(SDL_SaveFile(kept, "stay", 4));
    }
    StateAbout got;
    snprintf(path, sizeof path, "%s/short.xgs", dir);
    CHECK(SDL_SaveFile(path, "short", 5));
    stateAboutSweep(dir);
    CHECK(stateAboutRead(dir, keys[SDL_arraysize(keys) - 1], &got)); /* one unreadable header stops all removals */
    CHECK(SDL_RemovePath(path));
    stateAboutSweep(dir);
    for (size_t i = 0; i < SDL_arraysize(states); i++) {
        int exists = i + 1 < SDL_arraysize(states);
        CHECK(stateAboutRead(dir, keys[i], &got) == exists);
        snprintf(path, sizeof path, "%s/%s", dir, states[i]);
        if (exists) CHECK(SDL_RemovePath(path));
    }
    for (size_t i = 0; i < SDL_arraysize(foreign); i++) {
        snprintf(kept, sizeof kept, "%s/about/%s", dir, foreign[i]);
        CHECK(contents(kept, "stay"));
    }
}

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    char dir[1100], path[1200], folder[1200];
    snprintf(dir, sizeof dir, "%s/states", argv[1]);
    CHECK(SDL_CreateDirectory(dir));
    snprintf(folder, sizeof folder, "%s/about", dir);
    uint8_t state[257] = {1, 2, 3};
    state[256] = 9;
    snprintf(path, sizeof path, "%s-other.xgs", dir);
    CHECK(SDL_SaveFile(path, state, sizeof state));
    CHECK(stateAboutWrite(dir, path, stateAboutKey(state), &first));
    snprintf(path, sizeof path, "%s/../states-other.xgs", dir);
    CHECK(stateAboutWrite(dir, path, stateAboutKey(state), &first));
    CHECK(!SDL_GetPathInfo(folder, NULL));
    snprintf(path, sizeof path, "%s/slot1.xgs", dir);
    CHECK(SDL_SaveFile(path, state, sizeof state));
    checkReader(dir, path, state);
    checkSweep(dir);
    if (!failures) puts("stateabouttest: ok");
    return failures != 0;
}
