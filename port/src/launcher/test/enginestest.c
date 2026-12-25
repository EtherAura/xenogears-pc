/* The launcher's choice of engine and release (launcher/engines.c, included whole with its main renamed), in the
 * file with both releases: which of the four entries is asked, in what order, with which arguments, and what
 * XG_ENGINE_PICK and XG_RELEASE_PICK read at that moment.
 *
 * The entries are stand-ins. Each notes how it was asked, takes options off the arguments it was given, as
 * netplay's are taken, and returns the code planned for it: a hand-over (ENGINE_PASS, RELEASE_PASS) or a result. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define main enginesMain
#include "../engines.c"
#undef main

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

#define UNSET "(unset)" /* how a note says that a variable is not set */
#define DONE 7          /* a result of an entry that ran */
#define NONE 99         /* planned for an entry that should not be asked; no hand-over, so that main always ends */

enum { US_ORIGINAL, US_ENHANCED, JP_ORIGINAL, JP_ENHANCED };
static const char* const entryNames[] = {"US Original", "US Enhanced", "JP Original", "JP Enhanced"};

/* The launch arguments, and the list of them that main is given. */
enum { ARGS = 6 };
static const char* const given[ARGS + 1] = {"xenogears", "--netplay", "host", "--state", "a.state", "a.cue", NULL};
static char* callerArgs[ARGS + 1];

/* How each entry was asked, in order. */
enum { MOST = 3 };
typedef struct {
    int entry;
    int argc;
    const char* argv[ARGS + 1];
    char engine[32], release[32]; /* the two variables */
} Asked;
static Asked asked[MOST];
static int askedCount;
static int plan[MOST];

static void setVariable(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value != NULL ? value : ""); /* an empty value removes it */
#else
    if (value != NULL) setenv(name, value, 1);
    else unsetenv(name);
#endif
}

static void noteVariable(const char* name, char* out, size_t size) {
    const char* value = getenv(name);
    snprintf(out, size, "%s", value != NULL ? value : UNSET);
}

static int enter(int entry, int argc, char** argv) {
    int i = askedCount++;
    if (i >= MOST) return NONE;
    Asked* a = &asked[i];
    a->entry = entry;
    a->argc = argc;
    for (int k = 0; k <= argc && k <= ARGS; k++) a->argv[k] = argv[k];
    noteVariable("XG_ENGINE_PICK", a->engine, sizeof a->engine);
    noteVariable("XG_RELEASE_PICK", a->release, sizeof a->release);
    /* The first two options go, the rest move up with their NULL. */
    for (int k = 1; k + 2 <= argc && k + 2 <= ARGS; k++) argv[k] = argv[k + 2];
    return plan[i];
}

int xenogearsOriginalMain(int argc, char** argv) { return enter(US_ORIGINAL, argc, argv); }
int xenogearsEnhancedMain(int argc, char** argv) { return enter(US_ENHANCED, argc, argv); }
int xenogearsOriginalJpMain(int argc, char** argv) { return enter(JP_ORIGINAL, argc, argv); }
int xenogearsEnhancedJpMain(int argc, char** argv) { return enter(JP_ENHANCED, argc, argv); }

/* One start with the two variables as given (NULL: unset) and nothing noted yet: main's result, the entries
 * returning first, second and third. */
static int start(const char* engine, const char* release, int first, int second, int third) {
    setVariable("XG_ENGINE_PICK", engine);
    setVariable("XG_RELEASE_PICK", release);
    memset(asked, 0, sizeof asked);
    askedCount = 0;
    plan[0] = first;
    plan[1] = second;
    plan[2] = third;
    for (int k = 0; k <= ARGS; k++) callerArgs[k] = (char*)given[k];
    return enginesMain(ARGS, callerArgs);
}

/* Whether the i-th entry asked was this one, with the variables reading so; says what it was when not. */
static int was(int i, int entry, const char* engine, const char* release) {
    if (i >= askedCount) {
        printf("entry asked %d: none, not %s\n", i + 1, entryNames[entry]);
        return 0;
    }
    const Asked* a = &asked[i];
    if (a->entry == entry && strcmp(a->engine, engine) == 0 && strcmp(a->release, release) == 0) return 1;
    printf("entry asked %d: %s, XG_ENGINE_PICK %s, XG_RELEASE_PICK %s; not %s, %s, %s\n", i + 1,
           entryNames[a->entry], a->engine, a->release, entryNames[entry], engine, release);
    return 0;
}

static int sameText(const char* a, const char* b) {
    return a == NULL || b == NULL ? a == b : strcmp(a, b) == 0;
}

/* Whether the i-th entry asked got the whole argument list and its NULL; says which argument was wrong when not. */
static int gotAll(int i) {
    if (i >= askedCount) return 0;
    const Asked* a = &asked[i];
    int all = a->argc == ARGS;
    if (!all) printf("entry asked %d: %d arguments, not %d\n", i + 1, a->argc, ARGS);
    for (int k = 0; k <= ARGS; k++) {
        if (sameText(a->argv[k], given[k])) continue;
        printf("entry asked %d: argument %d is %s, not %s\n", i + 1, k, a->argv[k] != NULL ? a->argv[k] : "NULL",
               given[k] != NULL ? given[k] : "NULL");
        all = 0;
    }
    return all;
}

/* Nothing picked: the US Original alone, and its result is main's. */
static void noPick(void) {
    CHECK(start(NULL, NULL, DONE, NONE, NONE) == DONE);
    CHECK(askedCount == 1);
    CHECK(was(0, US_ORIGINAL, UNSET, UNSET));
    CHECK(start(NULL, NULL, 0, NONE, NONE) == 0);
    CHECK(askedCount == 1);
}

static void enginePassed(void) {
    CHECK(start(NULL, NULL, ENGINE_PASS, DONE, NONE) == DONE);
    CHECK(askedCount == 2);
    CHECK(was(0, US_ORIGINAL, UNSET, UNSET));
    CHECK(was(1, US_ENHANCED, "enhanced", UNSET));
}

/* The other release's entry is the same engine's, and finds that engine picked. */
static void releasePassed(void) {
    CHECK(start(NULL, NULL, RELEASE_PASS, DONE, NONE) == DONE);
    CHECK(askedCount == 2);
    CHECK(was(0, US_ORIGINAL, UNSET, UNSET));
    CHECK(was(1, JP_ORIGINAL, "original", "jp"));

    CHECK(start("enhanced", NULL, RELEASE_PASS, DONE, NONE) == DONE);
    CHECK(askedCount == 2);
    CHECK(was(0, US_ENHANCED, "enhanced", UNSET));
    CHECK(was(1, JP_ENHANCED, "enhanced", "jp"));
}

static void bothPassed(void) {
    CHECK(start(NULL, NULL, ENGINE_PASS, RELEASE_PASS, DONE) == DONE);
    CHECK(askedCount == 3);
    CHECK(was(0, US_ORIGINAL, UNSET, UNSET));
    CHECK(was(1, US_ENHANCED, "enhanced", UNSET));
    CHECK(was(2, JP_ENHANCED, "enhanced", "jp"));
}

/* The same hand-over a second time, or the engine's after the release's: status 1, and no entry more. */
static void passedAgain(void) {
    CHECK(start(NULL, NULL, ENGINE_PASS, ENGINE_PASS, NONE) == 1);
    CHECK(askedCount == 2);
    CHECK(was(1, US_ENHANCED, "enhanced", UNSET));

    CHECK(start(NULL, NULL, RELEASE_PASS, RELEASE_PASS, NONE) == 1);
    CHECK(askedCount == 2);
    CHECK(was(1, JP_ORIGINAL, "original", "jp"));

    CHECK(start(NULL, NULL, RELEASE_PASS, ENGINE_PASS, NONE) == 1);
    CHECK(askedCount == 2);
    CHECK(was(1, JP_ORIGINAL, "original", "jp"));
}

/* XG_ENGINE_PICK, in any case: that engine at once, and its ENGINE_PASS is refused. Another word, a longer or a
 * shorter one too, picks nothing: the Original is asked and may hand over. */
static void enginePicked(void) {
    static const struct { const char* word; int entry; } picks[] = {
        {"original", US_ORIGINAL}, {"Original", US_ORIGINAL}, {"oRiGiNaL", US_ORIGINAL},
        {"enhanced", US_ENHANCED}, {"Enhanced", US_ENHANCED}, {"eNhAnCeD", US_ENHANCED},
    };
    static const char* const unknown[] = {"modern", "enhanced2", "enhance"};
    for (size_t i = 0; i < sizeof picks / sizeof picks[0]; i++) {
        const char* word = picks[i].word;
        CHECK(start(word, NULL, DONE, NONE, NONE) == DONE);
        CHECK(askedCount == 1);
        CHECK(was(0, picks[i].entry, word, UNSET));
        CHECK(start(word, NULL, ENGINE_PASS, NONE, NONE) == 1);
        CHECK(askedCount == 1);
        CHECK(was(0, picks[i].entry, word, UNSET));
    }
    for (size_t i = 0; i < sizeof unknown / sizeof unknown[0]; i++) {
        CHECK(start(unknown[i], NULL, ENGINE_PASS, DONE, NONE) == DONE);
        CHECK(askedCount == 2);
        CHECK(was(0, US_ORIGINAL, unknown[i], UNSET));
        CHECK(was(1, US_ENHANCED, "enhanced", UNSET));
    }
}

/* XG_RELEASE_PICK, in any case: that release's Original at once; another word is the US release. The engine is
 * still open: ENGINE_PASS leads to the same release's Enhanced. */
static void releasePicked(void) {
    static const struct { const char* word; int original, enhanced; } picks[] = {
        {"us", US_ORIGINAL, US_ENHANCED}, {"US", US_ORIGINAL, US_ENHANCED}, {"uS", US_ORIGINAL, US_ENHANCED},
        {"jp", JP_ORIGINAL, JP_ENHANCED}, {"JP", JP_ORIGINAL, JP_ENHANCED}, {"Jp", JP_ORIGINAL, JP_ENHANCED},
        {"eu", US_ORIGINAL, US_ENHANCED},
    };
    for (size_t i = 0; i < sizeof picks / sizeof picks[0]; i++) {
        const char* word = picks[i].word;
        CHECK(start(NULL, word, DONE, NONE, NONE) == DONE);
        CHECK(askedCount == 1);
        CHECK(was(0, picks[i].original, UNSET, word));
        CHECK(start(NULL, word, ENGINE_PASS, DONE, NONE) == DONE);
        CHECK(askedCount == 2);
        CHECK(was(0, picks[i].original, UNSET, word));
        CHECK(was(1, picks[i].enhanced, "enhanced", word));
    }
    /* both picked */
    CHECK(start("enhanced", "jp", DONE, NONE, NONE) == DONE);
    CHECK(askedCount == 1);
    CHECK(was(0, JP_ENHANCED, "enhanced", "jp"));
}

/* Every entry gets the whole list, whatever the one before it took off its own, and the caller's stays as it was. */
static void arguments(void) {
    CHECK(start(NULL, NULL, ENGINE_PASS, RELEASE_PASS, DONE) == DONE);
    CHECK(askedCount == 3);
    CHECK(gotAll(0));
    CHECK(gotAll(1));
    CHECK(gotAll(2));
    for (int k = 0; k <= ARGS; k++) CHECK(callerArgs[k] == given[k]);
}

int main(void) {
    noPick();
    enginePassed();
    releasePassed();
    bothPassed();
    passedAgain();
    enginePicked();
    releasePicked();
    arguments();
    printf(failures ? "launcher_enginestest: %d failures\n" : "launcher_enginestest: ok\n", failures);
    return failures != 0;
}
