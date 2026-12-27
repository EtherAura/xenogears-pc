/* The lines read in each game (system/readlines.c, included whole), told which game runs by gameid.c itself: new
 * games, saves and states of made-up data in a folder of the test's own. Texts are made up too: no disc.
 *
 *   readlinestest DIR
 */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What readlines.c says in the log, counted. */
static int said;
static int sayLine(FILE* f, const char* format, ...) {
    (void)f, (void)format;
    said++;
    return 0;
}
#define fprintf sayLine
#include "system/readlines.c"
#undef fprintf

#include "common.h"
#include "pc_gameid.h"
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

static int kept; /* the player's game waits in memory: a match runs */
int stateKept(void) { return kept; }

struct XgState {
    int loading;
    size_t at;
    unsigned char bytes[64];
};
int xgStateLoading(const XgState* s) { return s->loading; }
void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    (void)tag;
    if (s->at + n > sizeof s->bytes) abort();
    if (s->loading) memcpy(p, s->bytes + s->at, n);
    else memcpy(s->bytes + s->at, p, n);
    s->at += n;
}

static XgState saveState(void) {
    XgState s = {0};
    gameIdStateIo(&s);
    return s;
}
static void loadState(XgState s) {
    s.at = 0;
    s.loading = 1;
    gameIdStateIo(&s);
}

/* ---- games and files ---------------------------------------------------- */

static u8 card[0x1F00];
static unsigned saveGame(void) {
    memset(card, 0, sizeof card);
    pcGameIdSaveTail(card);
    return portGameId();
}
static void loadGame(unsigned id) {
    memset(card, 0, sizeof card);
    if (id != 0) {
        memcpy(card + PC_GAMEID_TAIL_DATA, PC_GAMEID_MAGIC, PC_GAMEID_MAGIC_BYTES);
        for (int i = 0; i < 4; i++) card[PC_GAMEID_TAIL_DATA + PC_GAMEID_ID_AT + i] = (u8)(id >> (8 * i));
    }
    pcGameIdLoadTail(card);
}

static const char* folder;
static void useFolder(const char* name) {
    if (name[0] != '\0') snprintf(settingsFile, sizeof settingsFile, "%s/%s/settings.ini", folder, name);
    else snprintf(settingsFile, sizeof settingsFile, "%s/settings.ini", folder);
}
static const char* linesFile(unsigned id) {
    static char path[1024];
    if (id != 0) snprintf(path, sizeof path, "%s/lines-%08x.txt", folder, id);
    else snprintf(path, sizeof path, "%s/lines.txt", folder);
    return path;
}
static int there(const char* path) { return SDL_GetPathInfo(path, NULL); }
static int fileIs(unsigned id, const char* want) {
    size_t size;
    char* text = SDL_LoadFile(linesFile(id), &size);
    int same = text != NULL && size == strlen(want) && memcmp(text, want, size) == 0;
    if (text != NULL && !same) fprintf(stderr, "%s holds:\n%s", linesFile(id), text);
    SDL_free(text);
    return same;
}
static void putFile(unsigned id, const char* text, size_t size) {
    if (!SDL_SaveFile(linesFile(id), text, size)) abort();
}
static int filesIn(const char* path) {
    int n = 0;
    char** names = SDL_GlobDirectory(path, NULL, 0, &n);
    SDL_free(names);
    return n;
}

#define TITLE "# Xenogears: the lines read in this game (a number for each text)\n"

/* ---- a text's number ---------------------------------------------------- */

static uint64_t fnv(const unsigned char* p, int n) {
    uint64_t h = 0xCBF29CE484222325u;
    while (n-- > 0) {
        h ^= *p++;
        h *= 0x100000001B3u;
    }
    return h;
}

static void testHash(void) {
    enum { US = 0xFE, JP = 0xF8 };
    static const struct {
        const char* what;
        unsigned char text[12];
        int size, us, jp; /* the text's bytes with its end code on each release; 0: it has no end */
    } texts[] = {
        {"an empty text", {0, 0x41, 0}, 3, 1, 1},
        {"letters", {0x41, 0x42, 0, 0x43, 0}, 5, 3, 3},
        {"line and page codes", {0x01, 0x02, 0x01, 0x03, 0x41, 0}, 6, 6, 6},
        {"an operand of 0", {0x0F, 0x00, 0x00, 0x41, 0, 0x42, 0}, 7, 5, 5},
        {"another", {0x0F, 0x05, 0x00, 0x41, 0}, 5, 5, 5},
        {"two operands of 0", {0x0F, 0x03, 0x00, 0x00, 0x41, 0}, 6, 6, 6},
        {"an escape without operands", {0x0F, 0x04, 0, 0x41, 0}, 5, 3, 3},
        {"0B's operand is the next code too", {0x0F, 0x0B, 0, 0x41, 0}, 5, 3, 3},
        {"a letter's second byte 0, lead FE", {0xFE, 0x00, 0x41, 0, 0x42, 0}, 6, 4, 4},
        {"a letter's second byte 0, lead F8", {0xF8, 0x00, 0x41, 0, 0x42, 0}, 6, 2, 4},
        {"a letter's second byte 0F", {0xFE, 0x0F, 0x41, 0}, 4, 4, 4},
        {"FF FF", {0xFF, 0xFF, 0x41, 0}, 4, 4, 4},
        {"no end", {0x41, 0x42}, 2, 0, 0},
        {"no bytes", {0}, 0, 0, 0},
        {"an escape cut off", {0x41, 0x0F}, 2, 0, 0},
        {"an operand cut off", {0x41, 0x0F, 0x00}, 3, 0, 0},
        {"a letter cut off", {0x41, 0xFE}, 2, 0, 0},
        {"its last 0 is a letter's", {0x41, 0xFE, 0}, 3, 0, 0},
        {"its last 0 is an operand", {0x41, 0x0F, 0x03, 0, 0}, 5, 0, 0},
        {"an escape the printer does not know", {0x0F, 0x10, 0x41, 0}, 4, 0, 0},
    };
    for (size_t i = 0; i < SDL_arraysize(texts); i++) {
        const unsigned char* t = texts[i].text;
        uint64_t us = texts[i].us ? fnv(t, texts[i].us) : 0, jp = texts[i].jp ? fnv(t, texts[i].jp) : 0;
        EXPECTF(readLinesHash(t, texts[i].size, US) == us, " (%s, US)", texts[i].what);
        EXPECTF(readLinesHash(t, texts[i].size, JP) == jp, " (%s, JP)", texts[i].what);
    }
    EXPECT(readLinesHash(texts[0].text, 1, US) == 0xAF63BD4C8601B7DFu); /* FNV-1a's own value for one 0 */
    EXPECT(readLinesHash((const unsigned char*)"\xFF\xFF\0", 3, 0x100) != 0); /* FF FF whatever the lead */

    /* the same words in two places are one line, whatever follows them */
    static const unsigned char table[] = {0x30, 0x31, 0, 0x32, 0, 0x30, 0x31, 0, 0x33, 0};
    uint64_t first = readLinesHash(table, sizeof table, US), copy = readLinesHash(table + 5, sizeof table - 5, US);
    pcGameIdNewGame();
    readLinesNote(first);
    readLinesNote(copy);
    readLinesNote(readLinesHash(table + 3, sizeof table - 3, US));
    EXPECT(first != 0 && first == copy && readLinesCount() == 2);
    readLinesNote(readLinesHash(texts[12].text, 2, US)); /* a text without an end */
    EXPECT(readLinesCount() == 2 && !readLinesHas(0));
}

/* ---- games -------------------------------------------------------------- */

static void testGames(void) {
    /* a new game: in memory until its first save, then whole in its file, each further line added */
    int before = filesIn(folder);
    pcGameIdNewGame();
    EXPECT(readLinesCount() == 0);
    readLinesNote(0x1111);
    readLinesNote(0xABCDEF0123456789u);
    readLinesNote(0x1111);
    EXPECT(readLinesCount() == 2 && readLinesHas(0x1111) && readLinesHas(0xABCDEF0123456789u) && !readLinesHas(0x2222));
    EXPECT(filesIn(folder) == before);

    /* a state or the rewind before that save keeps the list, even over another game's; a new game empties it */
    XgState early = saveState();
    readLinesNote(0x2222);
    loadState(early);
    EXPECT(readLinesCount() == 3 && readLinesHas(0x2222));
    loadGame(0x77);
    EXPECT(readLinesCount() == 0);
    loadState(early);
    EXPECT(readLinesCount() == 3 && filesIn(folder) == before);

    /* a match starts a game of its own: the player's list waits for the player's game, and takes no line of it */
    kept = 1;
    pcGameIdNewGame();
    readLinesNote(0x9999);
    saveGame();
    kept = 0;
    loadState(early);
    EXPECT(readLinesCount() == 3 && !readLinesHas(0x9999) && filesIn(folder) == before);

    unsigned first = saveGame();
    EXPECT(first != 0 && filesIn(folder) == before + 1); /* (no temporary file left) */
    EXPECT(fileIs(first, TITLE "0000000000001111\nabcdef0123456789\n0000000000002222\n"));
    EXPECT(readLinesCount() == 3);
    readLinesNote(0x3333);
    readLinesNote(0x1111);
    EXPECT(fileIs(first, TITLE "0000000000001111\nabcdef0123456789\n0000000000002222\n0000000000003333\n"));

    /* the same game announced again and again: its file is left alone */
    XgState late = saveState();
    int asked = pathsAsked;
    for (int i = 0; i < 500; i++) {
        loadState(late);
        loadGame(first);
        if (readLinesCount() != 4) break;
    }
    EXPECT(pathsAsked == asked && readLinesCount() == 4);
    /* nor does the rewind over the first save, there and back */
    for (int i = 0; i < 500; i++) {
        loadState(early);
        loadState(late);
    }
    EXPECT(pathsAsked == asked && readLinesCount() == 4);

    /* back before the first save nothing is forgotten, and the next first save has another number */
    loadState(early);
    EXPECT(readLinesCount() == 4);
    readLinesNote(0x4444);
    EXPECT(pathsAsked == asked);
    unsigned second = saveGame();
    EXPECT(second != first);
    EXPECT(fileIs(second, TITLE "0000000000001111\nabcdef0123456789\n0000000000002222\n0000000000003333\n0000000000004444\n"));
    EXPECT(fileIs(first, TITLE "0000000000001111\nabcdef0123456789\n0000000000002222\n0000000000003333\n"));

    /* another game has its own list; going back brings the first one's, from its file */
    pcGameIdNewGame();
    EXPECT(readLinesCount() == 0);
    readLinesNote(0x5555);
    unsigned third = saveGame();
    EXPECT(fileIs(third, TITLE "0000000000005555\n"));
    loadGame(first);
    EXPECT(readLinesCount() == 4 && readLinesHas(0x3333) && !readLinesHas(0x5555));
    readLinesNote(0x6666);
    loadGame(third);
    EXPECT(readLinesCount() == 1 && readLinesHas(0x5555) && !readLinesHas(0x6666));
    loadGame(second);
    EXPECT(readLinesCount() == 5 && readLinesHas(0x4444));
    loadGame(first);
    EXPECT(readLinesCount() == 5 && readLinesHas(0x6666));
    asked = pathsAsked;
    for (int i = 0; i < 1000; i++) loadGame(first);
    EXPECT(pathsAsked == asked && readLinesCount() == 5);

    /* a game saved before it read a line has no file until it does */
    pcGameIdNewGame();
    unsigned quiet = saveGame();
    EXPECT(!there(linesFile(quiet)));
    readLinesNote(0x7777);
    EXPECT(fileIs(quiet, TITLE "0000000000007777\n"));
}

/* The saves without a number share a file; a game of theirs that gets one goes on with that list. */
static void testShared(void) {
    loadGame(0);
    EXPECT(readLinesCount() == 0);
    readLinesNote(0xA1);
    EXPECT(fileIs(0, TITLE "00000000000000a1\n"));
    loadGame(0x77);
    EXPECT(readLinesCount() == 0);
    loadGame(0);
    EXPECT(readLinesCount() == 1 && readLinesHas(0xA1));
    unsigned id = saveGame();
    readLinesNote(0xA2);
    EXPECT(fileIs(id, TITLE "00000000000000a1\n00000000000000a2\n"));
    EXPECT(fileIs(0, TITLE "00000000000000a1\n"));
    loadGame(0);
    EXPECT(readLinesCount() == 1);
}

/* ---- files -------------------------------------------------------------- */

static void testFiles(void) {
    /* the last line cut off by a crash: skipped, and the next one starts on a line of its own */
    static const char cut[] = TITLE "0000000000000001\n00000000000000";
    putFile(0x101, cut, sizeof cut - 1);
    loadGame(0x101);
    EXPECT(readLinesCount() == 1 && readLinesHas(1));
    readLinesNote(2);
    readLinesNote(3);
    EXPECT(fileIs(0x101, TITLE "0000000000000001\n00000000000000\n0000000000000002\n0000000000000003\n"));
    loadGame(0x77);
    loadGame(0x101);
    EXPECT(readLinesCount() == 3 && readLinesHas(2) && readLinesHas(3));

    /* an empty file */
    putFile(0x102, "", 0);
    loadGame(0x102);
    EXPECT(readLinesCount() == 0);
    readLinesNote(4);
    EXPECT(fileIs(0x102, TITLE "0000000000000004\n"));

    /* other text: only whole numbers are lines */
    static const char other[] = "hello\n\n0000000000000005 \n 0000000000000005\n00000000000000005\n000000000000000g\n"
                                "0000000000000000\n0x00000000000005\r\n00000000000000AB\r\n\0\0\n00000000000000ac";
    putFile(0x103, other, sizeof other - 1);
    loadGame(0x103);
    EXPECT(readLinesCount() == 2 && readLinesHas(0xAB) && readLinesHas(0xAC) && !readLinesHas(5));

    /* 2 MB of lines, each there twice, and 2 MB without a line break */
    enum { MANY = 2 * 1024 * 1024 / 17 };
    char* big = malloc(MANY * 17 + 1);
    if (big == NULL) abort();
    for (int i = 0; i < MANY; i++) snprintf(big + i * 17, 18, "%08x%08x\n", (unsigned)(i / 2) * 2654435761u, (unsigned)(i / 2 + 1));
    putFile(0x104, big, MANY * 17);
    loadGame(0x104);
    EXPECT(readLinesCount() == (MANY + 1) / 2);
    int found = 0;
    for (int i = 0; i < MANY; i += 2) found += readLinesHas((uint64_t)((unsigned)(i / 2) * 2654435761u) << 32 | (unsigned)(i / 2 + 1));
    EXPECT(found == (MANY + 1) / 2);
    readLinesNote(6);
    SDL_PathInfo info;
    EXPECT(SDL_GetPathInfo(linesFile(0x104), &info) && info.size == MANY * 17 + 17);
    memset(big, 'a', MANY * 17);
    putFile(0x105, big, MANY * 17);
    free(big);
    loadGame(0x105);
    EXPECT(readLinesCount() == 0);
    readLinesNote(7);
    loadGame(0x77);
    loadGame(0x105);
    EXPECT(readLinesCount() == 1 && readLinesHas(7));
}

/* A folder that cannot be written costs a line in the log; the list goes on, and is written once it can be. */
static void testUnwritable(void) {
    useFolder("later");
    char later[1024];
    snprintf(later, sizeof later, "%s/later", folder);
    said = 0;
    pcGameIdNewGame();
    readLinesNote(0xB1);
    unsigned id = saveGame();
    for (uint64_t line = 0xB2; line < 0xB8; line++) readLinesNote(line);
    EXPECT(said == 1 && readLinesCount() == 7 && readLinesHas(0xB1) && readLinesHas(0xB7) && !there(later));
    if (!SDL_CreateDirectory(later)) abort();
    readLinesNote(0xB8);
    EXPECT(said == 1 && filesIn(later) == 1);
    loadGame(0x77);
    pcGameIdNewGame();
    loadGame(id);
    EXPECT(readLinesCount() == 8 && readLinesHas(0xB1) && readLinesHas(0xB8));
    useFolder("");
}

/* Without a settings file the lists are in memory; without the switch there is none. */
static void testNothingWritten(void) {
    int before = filesIn(folder);
    noSettings = 1;
    said = 0;
    pcGameIdNewGame();
    readLinesNote(0xC1);
    saveGame();
    readLinesNote(0xC2);
    EXPECT(readLinesCount() == 2 && said == 0);
    noSettings = 0;
    EXPECT(filesIn(folder) == before);

    static const char* const off[] = {NULL, "", "0", "off"};
    for (size_t i = 0; i < SDL_arraysize(off); i++) {
        if (off[i] != NULL) SDL_setenv_unsafe("XG_TALK_SIGNS", off[i], 1);
        else SDL_unsetenv_unsafe("XG_TALK_SIGNS");
        int asked = pathsAsked;
        pcGameIdNewGame();
        readLinesNote(0xC3);
        EXPECT(!readLinesOn() && readLinesCount() == 0 && !readLinesHas(0xC3));
        saveGame();
        readLinesNote(0xC4);
        loadGame(0);
        readLinesNote(0xC5);
        EXPECT(readLinesCount() == 0 && !readLinesHas(0xA1) && pathsAsked == asked && filesIn(folder) == before);
        EXPECT(begun.list.count == 0 && saved.list.count == 0);
    }
    SDL_setenv_unsafe("XG_TALK_SIGNS", "1", 1);
    EXPECT(readLinesOn() && readLinesCount() == 1 && readLinesHas(0xA1)); /* the shared file's, untouched */
}

int main(int argc, char** argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: readlinestest DIR\n");
        return 2;
    }
    folder = argv[1];
    SDL_CreateDirectory(folder);
    useFolder("");
    SDL_setenv_unsafe("XG_TALK_SIGNS", "1", 1);
    testHash();
    testGames();
    testShared();
    testFiles();
    testUnwritable();
    testNothingWritten();
    printf("readlinestest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
