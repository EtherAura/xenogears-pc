/* The last texts of each game (extras/lastlines.c, included whole; its file's place from system/gameid.c), fed from a
 * made-up backlog that numbers, drops and forgets its entries as system/backlog.c does. No disc and no game.
 *
 * A text here is a letter: 'A' to 'Z' printed rows of a size and pixels of its own, 'a' to 'z' a film's caption. A
 * list is the string of its texts, the oldest first.
 *
 *   lastlinestest DIR
 */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What lastlines.c says in the log, counted. */
static int said;
static int sayLine(FILE* f, const char* format, ...) {
    (void)f, (void)format;
    said++;
    return 0;
}
#define fprintf sayLine
#include "extras/lastlines.c"
#undef fprintf

#include "system/savestate.h"

static int checks, failures;
#include "test/check.h"

/* ---- stand-ins ---------------------------------------------------------- */

static char settingsFile[1024];
static int noSettings;
static int pathsAsked; /* each use of a file asks for its place first (gameRecordPath) */
const char* settingsPath(void) {
    pathsAsked++;
    return noSettings ? NULL : settingsFile;
}
int xgStateLoading(const XgState* s) { return s != NULL; }
void xgStateIo(XgState* s, const char* tag, void* p, size_t n) { (void)s, (void)tag, (void)p, (void)n; }

GameState gameState;
static int kept, world, scene, online, match, gauntlet;
int stateKept(void) { return kept; }
int hwInWorld(void) { return world; }
int portSceneReplayActive(void) { return scene; }
int netplayActive(void) { return online; }
int pcArenaMatchOn(void) { return match; }
int pcGauntletLaunchActive(void) { return gauntlet; }

/* ---- the made-up backlog ------------------------------------------------ */

enum { LETTER = 5, STRIDE = 64, ROWS = 140, ENTRIES = 512 }; /* LETTER: its width in pixels, so rows end within a byte */
typedef struct {
    BacklogEntry e;
    uint8_t* pixels;
} Made;
static Made entries[ENTRIES];
static int count;
static uint32_t serial, made;
static int story = 10, room = 7; /* of the texts that begin now */

int backlogNewest(int back, BacklogEntry* out) {
    if (back < 0 || back >= BACKLOG_NEWEST || back >= count) return 0;
    *out = entries[count - 1 - back].e;
    return 1;
}

static void clearBacklog(void) {
    while (count > 0) free(entries[--count].pixels);
}

static Made* begin(int kind) {
    if (count == ENTRIES) abort();
    Made* m = &entries[count++];
    *m = (Made){{.serial = ++serial, .made = ++made, .kind = kind, .story = story, .room = room, .stride = STRIDE,
                 .body = 0x7FFF, .outline = 0x2108, .portrait = 3, .face = (const uint32_t*)entries}, NULL};
    return m;
}

/* The newest, done: the same as the one before it, it is dropped and its number used again. */
static void finish(void) {
    if (count < 2) return;
    const BacklogEntry *a = &entries[count - 1].e, *b = &entries[count - 2].e;
    if (a->kind != b->kind || a->rows != b->rows || a->width != b->width) return;
    if (a->text != NULL ? strcmp(a->text, b->text) != 0
                        : memcmp(a->pixels, b->pixels, (size_t)a->rows * BACKLOG_LINE * STRIDE) != 0) return;
    free(entries[--count].pixels);
    serial--;
}

static int rowsOf(int c) { return 1 + c % 3; }
static int lettersOf(int c) { return 3 + c % 5; }
static uint8_t pixel(int c, int row, int y, int x) {
    unsigned h = (unsigned)c * 2654435761u ^ (unsigned)(row * BACKLOG_LINE + y) * 83492791u ^ (unsigned)x * 73856093u;
    h ^= h >> 13;
    h *= 0x5BD1E995u;
    return (uint8_t)(h >> 15 & 3);
}

/* The letters [from, to) of text c, `line` a row. */
static void printPart(Made* m, int c, int line, int from, int to) {
    if (m->pixels == NULL) m->pixels = calloc(ROWS * BACKLOG_LINE, STRIDE);
    if (m->pixels == NULL) abort();
    m->e.pixels = m->pixels;
    for (int k = from; k < to; k++) {
        int row = k / line, x0 = k % line * LETTER;
        if (row >= m->e.rows) m->e.rows = row + 1;
        if (x0 + LETTER > m->e.width) m->e.width = x0 + LETTER;
        for (int y = 0; y < BACKLOG_LINE; y++) {
            for (int x = x0; x < x0 + LETTER; x++) m->pixels[(row * BACKLOG_LINE + y) * STRIDE + x] = pixel(c, row, y, x);
        }
    }
}
static void print(Made* m, int c, int from, int to) { printPart(m, c, lettersOf(c), from, to); }
static int whole(int c) { return rowsOf(c) * lettersOf(c); }

static const char* captionOf(int c) {
    static char text[26][48];
    snprintf(text[c - 'a'], sizeof text[0], "A caption: \xC3\xA9 %c%.*s", c, c - 'a', "..........................");
    return text[c - 'a'];
}

/* A window's next text: the last one is done, this one is there whole. */
static Made* say(int c) {
    finish();
    if (c >= 'a') {
        Made* m = begin(BACKLOG_MOVIE);
        m->e.stride = m->e.body = m->e.outline = 0;
        m->e.room = -1;
        m->e.text = captionOf(c);
        return m;
    }
    Made* m = begin(c % 2 ? BACKLOG_FIELD : BACKLOG_BATTLE);
    print(m, c, 0, whole(c));
    return m;
}
static void sayAll(const char* texts) {
    for (; *texts != '\0'; texts++) say(*texts);
}

/* ---- what the lists hold ------------------------------------------------ */

static int pixelsAre(const BacklogEntry* e, int c, int firstRow) {
    for (int y = 0; y < e->rows * BACKLOG_LINE; y++) {
        for (int x = 0; x < e->width; x++) {
            if (e->pixels[y * e->stride + x] != pixel(c, firstRow + y / BACKLOG_LINE, y % BACKLOG_LINE, x)) return 0;
        }
    }
    return 1;
}

static int textIs(const BacklogEntry* e, int c) {
    if (e->portrait != -1 || e->face != NULL) return 0;
    if (c >= 'a') return e->kind == BACKLOG_MOVIE && e->text != NULL && strcmp(e->text, captionOf(c)) == 0 && e->pixels == NULL && e->rows == 0 && e->room == -1;
    return e->kind == (c % 2 ? BACKLOG_FIELD : BACKLOG_BATTLE) && e->text == NULL && e->rows == rowsOf(c) &&
           e->width == lettersOf(c) * LETTER && e->body == 0x7FFF && e->outline == 0x2108 && pixelsAre(e, c, 0);
}

static int listIs(const BacklogEntry* got, int n, const char* want) {
    int ok = n == (int)strlen(want);
    for (int i = 0; ok && i < n; i++) ok = got[i].serial == (uint32_t)(i + 1) && textIs(&got[i], want[i]);
    if (!ok) {
        fprintf(stderr, "want %s, have %d texts: ", want, n);
        for (int i = 0; i < n; i++) {
            int c = 'A';
            while (c <= 'z' && !(c <= 'Z' || c >= 'a')) c++;
            for (; c <= 'z'; c++) {
                if ((c <= 'Z' || c >= 'a') && textIs(&got[i], c)) break;
            }
            fputc(c <= 'z' ? c : '?', stderr);
        }
        fputc('\n', stderr);
    }
    return ok;
}

static BacklogEntry got[LASTLINES_TEXTS];
static int here(const char* want) { return listIs(got, lastLinesHere(0xFFFF, got), want); }
static int of(unsigned id, const char* want) { return listIs(got, lastLinesOf(id, 0xFFFF, got), want); }
static int fileHolds(unsigned id, const char* want) {
    lastLinesOf(0xFFFFFFFEu, 0, got); /* the page looked at another game: this one is read again */
    return of(id, want);
}

/* ---- games and files ---------------------------------------------------- */

/* (With an empty backlog: a case's first text is not its last one's again.) */
static void newGame(void) {
    lastLinesGame(0, 1, 0);
    clearBacklog();
}
static void firstSave(unsigned id) { lastLinesGame(id, 0, 1); }
static void loadGame(unsigned id) { lastLinesGame(id, 0, 0); }

static const char* folder;
static void useFolder(const char* name) { snprintf(settingsFile, sizeof settingsFile, "%s/%s/settings.ini", folder, name); }
static const char* fileOf(unsigned id) {
    static char path[1100];
    snprintf(path, sizeof path, "%.*slastlines-%08x.bin", (int)(strlen(settingsFile) - strlen("settings.ini")), settingsFile, id);
    return path;
}
static int there(unsigned id) { return SDL_GetPathInfo(fileOf(id), NULL); }
static void putBytes(unsigned id, const void* bytes, size_t size) {
    if (!SDL_SaveFile(fileOf(id), bytes, size)) abort();
}
static int filesIn(const char* name) {
    char path[1100];
    snprintf(path, sizeof path, "%s/%s", folder, name);
    int n = 0;
    SDL_free(SDL_GlobDirectory(path, NULL, 0, &n));
    return n;
}
static void makeFolder(const char* name) {
    char path[1100];
    snprintf(path, sizeof path, "%s/%s", folder, name);
    if (!SDL_CreateDirectory(path)) abort();
}

/* ---- the list ----------------------------------------------------------- */

static const char ABC[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";

static void testLimits(void) {
    /* 30 texts: the newest 24, pixel for pixel, in memory and from the file */
    newGame();
    EXPECT(here(""));
    sayAll("ABCDEF");
    sayAll("GHIJKLMNOPQRSTUVWXYZabcd");
    EXPECT(here("GHIJKLMNOPQRSTUVWXYZabcd"));
    firstSave(0x100);
    lastLinesWrite();
    EXPECT(fileHolds(0x100, "GHIJKLMNOPQRSTUVWXYZabcd") && here("GHIJKLMNOPQRSTUVWXYZabcd"));
    loadGame(0x1FF);
    EXPECT(here(""));
    loadGame(0x100);
    EXPECT(here("GHIJKLMNOPQRSTUVWXYZabcd"));
    say('A');
    EXPECT(here("HIJKLMNOPQRSTUVWXYZabcdA"));
    /* taken one by one it is the same */
    newGame();
    for (const char* c = ABC; *c != '\0'; c++) {
        say(*c);
        lastLinesTick(0);
    }
    EXPECT(here("CDEFGHIJKLMNOPQRSTUVWXYZ"));

    /* 120 rows: eight texts of 14, not nine; the oldest go first and whole */
    newGame();
    for (int i = 0; i < 10; i++) printPart(begin(BACKLOG_FIELD), 'A' + i, 2, 0, 28);
    int n = lastLinesHere(0xFFFF, got), right = 0;
    for (int i = 0; i < n; i++) right += got[i].rows == 14 && pixelsAre(&got[i], 'C' + i, 0);
    EXPECT(n == 8 && right == 8);
    printPart(begin(BACKLOG_FIELD), 'K', 2, 0, 16); /* 8 more rows: 120 */
    EXPECT(lastLinesHere(0xFFFF, got) == 9 && got[0].rows == 14 && pixelsAre(&got[0], 'C', 0));
    printPart(&entries[count - 1], 'K', 2, 16, 18); /* and one: 121 */
    EXPECT(lastLinesHere(0xFFFF, got) == 8 && got[0].rows == 14 && pixelsAre(&got[0], 'D', 0) && got[7].rows == 9);

    /* one longer text: its last 120 rows, also as it goes on, and from the file */
    Made* m = begin(BACKLOG_FIELD);
    printPart(m, 'L', 2, 0, 2 * 130);
    EXPECT(lastLinesHere(0xFFFF, got) == 1 && got[0].rows == 120 && pixelsAre(&got[0], 'L', 10));
    printPart(m, 'L', 2, 2 * 130, 2 * 131);
    EXPECT(lastLinesHere(0xFFFF, got) == 1 && got[0].rows == 120 && pixelsAre(&got[0], 'L', 11));
    firstSave(0x101);
    lastLinesWrite();
    lastLinesOf(1, 0, got);
    loadGame(0);
    EXPECT(lastLinesOf(0x101, 0xFFFF, got) == 1 && got[0].rows == 120 && got[0].width == 10 && pixelsAre(&got[0], 'L', 11));
    say('A');
    EXPECT(here("A"));

    /* a text that is not of the player's story is left out */
    newGame();
    say('A');
    story = -1;
    sayAll("BCb");
    story = 10;
    say('D');
    EXPECT(here("AD"));
}

static void testGrowing(void) {
    /* a text taken at each letter, written half done, and once more when it is whole */
    newGame();
    firstSave(0x110);
    say('A');
    Made* m = begin(BACKLOG_BATTLE);
    print(m, 'B', 0, 2);
    lastLinesWrite();
    EXPECT(lastLinesOf(0x110, 0xFFFF, got) == 2 && got[1].rows == 1 && got[1].width == 2 * LETTER);
    int longer = 1;
    for (int k = 2; k < whole('B'); k++) {
        print(m, 'B', k, k + 1);
        lastLinesTick(0);
        longer &= lastLinesHere(0xFFFF, got) == 2 && got[1].rows == k / lettersOf('B') + 1 && pixelsAre(&got[0], 'A', 0);
    }
    EXPECT(longer && here("AB"));
    lastLinesWrite();
    EXPECT(here("AB"));
    loadGame(0x1FF);
    EXPECT(of(0x110, "AB"));
    loadGame(0x110);
    say('C');
    EXPECT(here("ABC"));

    /* two windows side by side: the older of the two goes on after the newer began */
    newGame();
    Made* one = begin(BACKLOG_FIELD);
    print(one, 'C', 0, 1);
    lastLinesTick(0);
    Made* two = begin(BACKLOG_BATTLE);
    print(two, 'D', 0, 1);
    lastLinesTick(0);
    print(one, 'C', 1, whole('C'));
    lastLinesTick(0);
    print(two, 'D', 1, whole('D'));
    EXPECT(here("CD"));

    /* a text that has left the newest 24 stays as it was */
    newGame();
    say('A');
    lastLinesTick(0);
    story = -1;
    for (int i = 0; i < 40; i++) {
        say('B' + i % 2);
        lastLinesTick(0);
    }
    story = 10;
    say('E');
    EXPECT(here("AE"));
}

/* The same text right after itself counts once, whether the backlog keeps it once or twice. */
static void testTwice(void) {
    newGame();
    sayAll("AAABBA");
    EXPECT(here("ABA"));
    say('a');
    say('a');
    EXPECT(here("ABAa"));
    /* the backlog keeps it twice: two windows at once, or two portraits */
    print(begin(BACKLOG_FIELD), 'C', 0, whole('C'));
    print(begin(BACKLOG_FIELD), 'C', 0, whole('C'));
    print(begin(BACKLOG_FIELD), 'E', 0, whole('E'));
    EXPECT(here("ABAaCE"));
    /* with one left out between the two */
    story = -1;
    say('B');
    story = 10;
    say('E');
    EXPECT(here("ABAaCE"));
    /* the same start and then more is another text */
    Made* m = begin(BACKLOG_FIELD);
    print(m, 'E', 0, whole('E'));
    EXPECT(here("ABAaCE"));
    printPart(m, 'E', lettersOf('E'), whole('E'), whole('E') + 1);
    EXPECT(lastLinesHere(0xFFFF, got) == 7 && got[6].rows == rowsOf('E') + 1 && textIs(&got[5], 'E'));
    /* and one that is said again after the file was read */
    newGame();
    firstSave(0x120);
    sayAll("AB");
    loadGame(0x1FF);
    clearBacklog();
    loadGame(0x120);
    say('B');
    EXPECT(here("AB"));
    /* 30 times each, kept each time by the backlog, they push nothing out */
    newGame();
    say('A');
    for (int i = 0; i < 30; i++) {
        print(begin(BACKLOG_FIELD), 'C', 0, whole('C'));
        lastLinesTick(0);
    }
    EXPECT(here("AC"));
}

/* The backlog drops a text said twice and gives its number to the next one. `every`: the list looks at each letter;
 * else only at the start of the text that is dropped and at the end. */
static void testSerial(void) {
    for (int every = 0; every < 2; every++) {
        for (int left = 0; left < 2; left++) { /* the text it repeats is not in the list: only this one is */
            newGame();
            say('A');
            story = left ? -1 : 10;
            say('B');
            story = 10;
            lastLinesTick(0);
            Made* m = begin(BACKLOG_BATTLE);
            uint32_t number = m->e.serial, which = m->e.made;
            for (int k = 0; k < whole('B'); k++) {
                print(m, 'B', k, k + 1);
                if (every || k == 0) lastLinesTick(0);
            }
            EXPECT(lastLinesHere(0xFFFF, got) >= 2);
            m = say('C');
            EXPECTF(m->e.serial == number && m->e.made != which, "serial %u", (unsigned)m->e.serial);
            EXPECTF(here("ABC"), "every %d, left out %d", every, left);
            say('D');
            EXPECT(here("ABCD"));
        }
    }
    /* seen half done and dropped, with nothing after it yet; then with two dropped in a row */
    for (int left = 0; left < 2; left++) {
        newGame();
        say('A');
        story = left ? -1 : 10;
        say('B');
        story = 10;
        Made* m = begin(BACKLOG_BATTLE);
        print(m, 'B', 0, 1);
        lastLinesTick(0);
        print(m, 'B', 1, whole('B'));
        finish();
        EXPECT(here("AB"));
        say('B');
        finish();
        EXPECT(here("AB"));
        sayAll("BBCC");
        EXPECT(here("ABC"));
    }
    /* a full list loses no text to one that turns out to be said twice */
    newGame();
    sayAll("ABCDEFGHIJKLMNOPQRSTUVWX");
    lastLinesTick(0);
    Made* m = begin('X' % 2 ? BACKLOG_FIELD : BACKLOG_BATTLE);
    print(m, 'X', 0, 1);
    EXPECT(lastLinesHere(0xFFFF, got) == 24 && textIs(&got[0], 'B'));
    print(m, 'X', 1, whole('X'));
    EXPECT(here("ABCDEFGHIJKLMNOPQRSTUVWX"));
    say('Y');
    EXPECT(here("BCDEFGHIJKLMNOPQRSTUVWXY"));

    /* the backlog forgets (the player turned it off): the list does not, and nothing comes twice */
    newGame();
    sayAll("AB");
    lastLinesTick(0);
    clearBacklog();
    EXPECT(here("AB"));
    sayAll("CD");
    EXPECT(here("ABCD"));
    say('D');
    clearBacklog();
    sayAll("EF");
    EXPECT(here("ABCDEF"));

    /* the old game's last text said again as the new one's first, which the backlog drops: the new game's too */
    newGame();
    firstSave(0x130);
    sayAll("AB");
    loadGame(0x131);
    EXPECT(here(""));
    say('B');
    EXPECT(here("B"));
    say('C');
    EXPECT(here("BC") && of(0x130, "AB"));
}

/* ---- games -------------------------------------------------------------- */

static void testGames(void) {
    /* a new game: in memory until it gets its number */
    newGame(); /* (writes the last game's) */
    int before = filesIn("lists");
    sayAll("AB");
    lastLinesWrite();
    EXPECT(here("AB") && filesIn("lists") == before);
    /* back in a state from before its first save: nothing is taken back, also over another game's */
    for (int i = 0; i < 100; i++) loadGame(0);
    EXPECT(here("AB"));
    loadGame(0x1FF);
    EXPECT(here(""));
    loadGame(0);
    EXPECT(here("AB") && filesIn("lists") == before);
    firstSave(0x200);
    EXPECT(here("AB") && !there(0x200));
    say('C');
    lastLinesWrite();
    EXPECT(filesIn("lists") == before + 1 && fileHolds(0x200, "ABC")); /* (no other name is left) */

    /* the same state after that save: the list stays, and goes on under the next first save's number */
    say('D');
    loadGame(0);
    EXPECT(of(0x200, "ABCD") && here("ABCD"));
    say('E');
    lastLinesWrite();
    EXPECT(here("ABCDE") && fileHolds(0x200, "ABCD"));
    /* the rewind over the first save, there and back many times: one write for what is new, no reading */
    int asked = pathsAsked;
    for (int i = 0; i < 500; i++) {
        loadGame(0x200);
        loadGame(0);
    }
    EXPECT(pathsAsked == asked + 1 && here("ABCDE"));
    firstSave(0x201);
    lastLinesWrite();
    EXPECT(fileHolds(0x201, "ABCDE") && fileHolds(0x200, "ABCDE"));

    /* the same number again: nothing, not even its file */
    asked = pathsAsked;
    for (int i = 0; i < 500; i++) loadGame(0x201);
    EXPECT(pathsAsked == asked && here("ABCDE"));

    /* a new game starts empty; a game's first texts are its own */
    say('F');
    newGame();
    EXPECT(here("") && of(0x201, "ABCDEF"));

    /* two games in turn; a file is read when it is needed and not before */
    loadGame(0x200);
    say('X');
    asked = pathsAsked;
    loadGame(0x201);
    EXPECT(pathsAsked == asked + 2); /* 200's list was read, then written */
    lastLinesTick(0);
    EXPECT(pathsAsked == asked + 2);
    say('Y');
    EXPECT(here("ABCDEFY") && of(0x200, "ABCDEX"));
    loadGame(0x200);
    say('Z');
    EXPECT(here("ABCDEXZ") && of(0x201, "ABCDEFY"));
    loadGame(0x201);
    EXPECT(here("ABCDEFY") && of(0x200, "ABCDEXZ") && filesIn("lists") == before + 2);
    /* a text still printing when the game changes stays the old game's, as it was */
    Made* m = begin(BACKLOG_FIELD);
    print(m, 'G', 0, whole('G'));
    loadGame(0x200);
    printPart(m, 'G', lettersOf('G'), whole('G'), whole('G') + 3);
    EXPECT(here("ABCDEXZ") && of(0x201, "ABCDEFYG"));

    /* a match while the player's game waits: its new game and its numbers are not the player's */
    newGame();
    sayAll("KL");
    kept = 1;
    lastLinesGame(0, 1, 0);
    firstSave(0x2FF);
    loadGame(0x200);
    kept = 0;
    loadGame(0);
    EXPECT(here("KL") && !there(0x2FF));

    /* number 0 has no file, whatever is asked */
    before = filesIn("lists");
    loadGame(0x200);
    loadGame(0);
    say('M');
    lastLinesWrite();
    lastLinesTick(0);
    lastLinesTick(PAUSE * 2);
    EXPECT(here("KLM") && lastLinesOf(0, 0xFFFF, got) == 0 && filesIn("lists") == before);
}

static void testStep(void) {
    newGame();
    firstSave(0x210);
    static const int steps[] = {5, 7, 6, 0xFFFF, 0};
    for (int i = 0; i < 5; i++) {
        story = steps[i];
        room = i == 3 ? 0xFFF : i;
        say('A' + i);
    }
    story = 10, room = 7;
    for (int file = 0; file < 2; file++) {
        EXPECT(listIs(got, lastLinesOf(0x210, 6, got), "ACE") && got[1].story == 6 && got[1].room == 2);
        EXPECT(listIs(got, lastLinesOf(0x210, 5, got), "AE") && listIs(got, lastLinesOf(0x210, 0, got), "E"));
        EXPECT(listIs(got, lastLinesOf(0x210, 0xFFFE, got), "ABCE"));
        EXPECT(lastLinesOf(0x210, -1, got) == 0);
        EXPECT(listIs(got, lastLinesOf(0x210, 0xFFFF, got), "ABCDE") && got[3].story == 0xFFFF && got[3].room == 0xFFF);
        if (!file) EXPECT(listIs(got, lastLinesHere(6, got), "ACE"));
        loadGame(0x1FF);
    }
}

/* ---- files -------------------------------------------------------------- */

static void testLayout(void) {
    /* a text of one letter, a caption, byte for byte */
    newGame();
    firstSave(0x300);
    story = 0x1234, room = 0xABC;
    print(begin(BACKLOG_BATTLE), 'A', 0, 1);
    story = 10, room = 7;
    finish();
    begin(BACKLOG_MOVIE)->e = (BacklogEntry){.serial = serial, .made = made, .kind = BACKLOG_MOVIE, .story = 10, .room = -1, .text = "Hi"};
    lastLinesWrite();
    size_t size;
    uint8_t* file = SDL_LoadFile(fileOf(0x300), &size);
    if (file == NULL) abort();
    static const uint8_t head[] = {'X', 'G', 'L', 'T', 1, 0, 2, 0, 14 + 26, 0, 0, 0, 2, 0, 0x34, 0x12, 0xBC, 0x0A, 1, 0, 5, 0, 0xFF, 0x7F, 0x08, 0x21};
    static const uint8_t tail[] = {14 + 2, 0, 0, 0, 3, 0, 10, 0, 0xFF, 0xFF, 0, 0, 0, 0, 0, 0, 0, 0, 'H', 'i'};
    EXPECT(size == sizeof head + 26 + sizeof tail && memcmp(file, head, sizeof head) == 0);
    int right = 0;
    for (int y = 0; size == sizeof head + 26 + sizeof tail && y < 13; y++) {
        const uint8_t* p = file + sizeof head + y * 2;
        right += p[0] == (pixel('A', 0, y, 0) | pixel('A', 0, y, 1) << 2 | pixel('A', 0, y, 2) << 4 | pixel('A', 0, y, 3) << 6) &&
                 p[1] == pixel('A', 0, y, 4);
    }
    EXPECT(right == 13 && memcmp(file + size - sizeof tail, tail, sizeof tail) == 0);
    SDL_free(file);
}

/* A file whose first text has one of its numbers replaced: the texts before it are read, none after. */
static int readsWith(const uint8_t* file, size_t size, size_t at, unsigned value) {
    uint8_t* bad = malloc(size);
    if (bad == NULL) abort();
    memcpy(bad, file, size);
    put16(bad + at, value);
    putBytes(0x3F0, bad, size);
    free(bad);
    lastLinesOf(0xFFFFFFFEu, 0, got);
    return lastLinesOf(0x3F0, 0xFFFF, got);
}

static void testWrongFiles(void) {
    static const char texts[] = "ABaCD";
    newGame();
    firstSave(0x310);
    sayAll(texts);
    lastLinesWrite();
    size_t size;
    uint8_t* file = SDL_LoadFile(fileOf(0x310), &size);
    if (file == NULL) abort();

    /* cut at every length: up to the last whole text */
    size_t ends[5], at = 8, second = 0;
    for (int i = 0; i < 5; i++) {
        at += 4 + get32(file + at);
        ends[i] = at;
        if (i == 0) second = at;
    }
    EXPECT(at == size);
    int right = 0;
    for (size_t n = 0; n <= size; n++) {
        char want[sizeof texts] = "";
        for (int i = 0; i < 5 && ends[i] <= n; i++) memcpy(want, texts, (size_t)i + 1);
        putBytes(0x311, file, n);
        right += fileHolds(0x311, want);
    }
    EXPECTF(right == (int)size + 1, "%d of %d", right, (int)size + 1);

    /* another version, a wrong mark, more texts than a list has: empty, and replaced at the next write */
    EXPECT(readsWith(file, size, 8 + 4, 1) == 5); /* (nothing wrong: 'A' as a field text) */
    static const struct { size_t at; unsigned value; } heads[] = {{0, 'X' | 'g' << 8}, {2, 'L' | 'S' << 8}, {4, 0}, {4, 2}, {4, 0x101}, {6, 25}, {6, 0xFFFF}, {6, 0}};
    for (size_t i = 0; i < SDL_arraysize(heads); i++) EXPECTF(readsWith(file, size, heads[i].at, heads[i].value) == 0, "head %d", (int)i);
    readsWith(file, size, 4, 2);
    loadGame(0x3F0);
    EXPECT(here(""));
    say('Q');
    loadGame(0x1FF);
    EXPECT(fileHolds(0x3F0, "Q"));

    /* the second text's numbers, each wrong in turn: its length, kind, room, rows, width */
    const struct { size_t at; unsigned value; } numbers[] = {
        {0, 0}, {0, 13}, {0, 14}, {0, get16(file + second) - 1}, {0, get16(file + second) + 1}, {0, 0xFFFF}, {2, 1}, {2, 0xFFFF},
        {4, 3}, {4, 4}, {4, 0xFFFF}, {8, 0x1000}, {8, 0xFFFE}, {10, 0}, {10, 121}, {10, 0xFFFF}, {12, 0}, {12, 1025}, {12, 0xFFFF}};
    for (size_t i = 0; i < SDL_arraysize(numbers); i++) {
        EXPECTF(readsWith(file, size, second + numbers[i].at, numbers[i].value) == 1 && textIs(&got[0], 'A'), "number %d", (int)i);
    }
    /* a caption with a 0 in it, or with rows */
    EXPECT(readsWith(file, size, ends[1] + 4 + 14, 'A') == 2 && readsWith(file, size, ends[1] + 4 + 6, 1) == 2);

    /* an empty file, and random bytes: alone, after a good head, and one byte of a good file changed */
    putBytes(0x312, "", 0);
    EXPECT(fileHolds(0x312, ""));
    uint8_t* noise = malloc(size);
    if (noise == NULL) abort();
    Uint64 seed = 12345;
    int most = 0, wrong = 0;
    for (int i = 0; i < 3000; i++) {
        if (i % 3 == 2) memcpy(noise, file, size);
        else for (size_t k = 0; k < size; k++) noise[k] = (uint8_t)SDL_rand_bits_r(&seed);
        if (i % 3 == 1) memcpy(noise, file, 8);
        if (i % 3 == 2) noise[SDL_rand_r(&seed, (Sint32)size)] = (uint8_t)SDL_rand_bits_r(&seed);
        putBytes(0x313, noise, size);
        lastLinesOf(0xFFFFFFFEu, 0, got);
        int n = lastLinesOf(0x313, 0xFFFF, got);
        if (n > most) most = n;
        if (i % 3 == 0) wrong += n != 0;
        for (int t = 0; t < n; t++) {
            if (got[t].text != NULL) wrong += got[t].kind != BACKLOG_MOVIE || strlen(got[t].text) == 0;
            else wrong += got[t].rows < 1 || got[t].rows > 120 || got[t].width < 1 || got[t].stride < got[t].width || got[t].pixels[got[t].rows * 13 * got[t].stride - 1] > 3;
        }
    }
    EXPECTF(wrong == 0 && most == 5, "%d wrong, %d at most", wrong, most);
    free(noise);
    SDL_free(file);
}

/* A folder that cannot be written costs one try and one line of the log for a game. */
static void testUnwritable(void) {
    useFolder("missing");
    said = 0;
    newGame();
    say('A');
    firstSave(0x400);
    lastLinesWrite();
    EXPECT(said == 1 && here("A"));
    int asked = pathsAsked;
    makeFolder("missing");
    say('B');
    lastLinesWrite();
    lastLinesTick(0);
    lastLinesTick(PAUSE * 2);
    EXPECT(said == 1 && pathsAsked == asked && here("AB") && filesIn("missing") == 0);
    /* another game has its own try, and coming back is no second one */
    loadGame(0x401);
    say('C');
    lastLinesWrite();
    EXPECT(said == 1 && fileHolds(0x401, "C"));
    loadGame(0x400);
    say('D');
    lastLinesWrite();
    EXPECT(said == 1 && here("ABD") && filesIn("missing") == 1);
    /* the new file cannot take the old one's place: the same, and it is not left behind */
    makeFolder("missing/lastlines-00000402.bin");
    makeFolder("missing/lastlines-00000402.bin/full");
    loadGame(0x402);
    say('E');
    lastLinesWrite();
    say('F');
    lastLinesWrite();
    EXPECT(said == 2 && here("EF") && filesIn("missing") == 3);
    useFolder("lists");
}

static void testNoSettings(void) {
    int before = filesIn("lists");
    said = 0;
    noSettings = 1;
    newGame();
    say('A');
    firstSave(0x410);
    lastLinesWrite();
    say('B');
    lastLinesTick(0);
    lastLinesTick(PAUSE * 2);
    EXPECT(here("AB") && said == 0 && of(0x200, ""));
    loadGame(0x200);
    EXPECT(here(""));
    noSettings = 0;
    EXPECT(filesIn("lists") == before && !there(0x410));
    newGame();
}

/* Ten seconds after the last letter, on any clock that rises. */
static void testTick(void) {
    static const uint64_t starts[] = {0, UINT64_C(5000000000), UINT64_C(0xF000000000000000)};
    const uint64_t second = UINT64_C(1000000000);
    for (unsigned i = 0; i < 3; i++) {
        uint64_t t = starts[i];
        unsigned id = 0x500 + i;
        newGame();
        firstSave(id);
        lastLinesTick(t);
        lastLinesTick(t + 20 * second);
        EXPECT(!there(id)); /* nothing to write */
        t += 30 * second;
        Made* m = begin(BACKLOG_FIELD);
        print(m, 'A', 0, 1);
        lastLinesTick(t);
        lastLinesTick(t + 9 * second);
        EXPECT(!there(id));
        print(m, 'A', 1, whole('A')); /* more letters: ten seconds from these */
        lastLinesTick(t + 9 * second);
        lastLinesTick(t + 11 * second);
        lastLinesTick(t + 18 * second);
        EXPECT(!there(id));
        lastLinesTick(t + 20 * second);
        EXPECT(there(id) && lastLinesHere(0xFFFF, got) == 1);
        SDL_RemovePath(fileOf(id));
        lastLinesTick(t + 60 * second);
        EXPECT(!there(id)); /* written once */
        finish();
    }
    /* a new game's texts wait for its number, then as long after it */
    newGame();
    say('B');
    lastLinesTick(0);
    lastLinesTick(100 * second);
    firstSave(0x510);
    lastLinesTick(101 * second);
    lastLinesTick(110 * second);
    EXPECT(!there(0x510));
    lastLinesTick(112 * second);
    EXPECT(there(0x510) && fileHolds(0x510, "B"));
}

/* ---- a text that begins ------------------------------------------------- */

static int stampIs(int kind, int own, int wantStory, int wantRoom) {
    int s = 99, r = 99, is = lastLinesStamp(kind, &s, &r);
    return is == own && s == wantStory && r == wantRoom;
}

static void testStamp(void) {
    gameState.m1930_fieldVarsBackup[0] = 0xFFF0;
    gameState.m231A_fieldID = 0xC123;
    EXPECT(stampIs(BACKLOG_FIELD, 1, 0xFFF0, 0x123));
    EXPECT(stampIs(BACKLOG_BATTLE, 1, 0xFFF0, 0x123));
    EXPECT(stampIs(BACKLOG_WORLDMAP, 1, 0xFFF0, -1));
    EXPECT(stampIs(BACKLOG_MOVIE, 1, 0xFFF0, -1));
    gameState.m1930_fieldVarsBackup[0] = 0;
    gameState.m231A_fieldID = 0;
    EXPECT(stampIs(BACKLOG_FIELD, 1, 0, 0));
    static const struct { const char* what; int* on; int value; } others[] = {
        {"a viewer of the extras", &world, 1}, {"a gallery scene", &scene, 1}, {"online", &online, 1}, {"a match", &match, 1},
        {"an online match", &match, 2}, {"a gauntlet", &gauntlet, 1}};
    for (size_t i = 0; i < SDL_arraysize(others); i++) {
        *others[i].on = others[i].value;
        for (int kind = BACKLOG_FIELD; kind <= BACKLOG_MOVIE; kind++) EXPECTF(stampIs(kind, 0, -1, -1), "%s, kind %d", others[i].what, kind);
        *others[i].on = 0;
        EXPECTF(stampIs(BACKLOG_FIELD, 1, 0, 0), "after %s", others[i].what);
    }
}

int main(int argc, char** argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: lastlinestest DIR\n");
        return 2;
    }
    folder = argv[1];
    makeFolder("lists");
    useFolder("lists");
    testLimits();
    testGrowing();
    testTwice();
    testSerial();
    testGames();
    testStep();
    testLayout();
    testWrongFiles();
    testUnwritable();
    testNoSettings();
    testTick();
    testStamp();
    printf("lastlinestest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
