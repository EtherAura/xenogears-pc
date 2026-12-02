/*
 * The main of an executable with both engines (port/CMakeLists.txt
 * XG_ENGINE=both; port/src/system/engine.c). The Original and the Enhanced
 * engine are two parts of the file, each the whole game with its platform
 * layer and menu, linked from its own objects with every name but its entry
 * local (tools/engine_part.py); this picks one and calls it.
 *
 *   XG_ENGINE_PICK=original|enhanced   the engine to run, no question asked:
 *                                      set by a running game that starts this
 *                                      file again as another engine, and by
 *                                      each engine for what it starts
 *   otherwise                          the Original's entry, which returns
 *                                      ENGINE_PASS before anything has started
 *                                      when the setting `engine` (XG_ENGINE for
 *                                      one run) names the Enhanced; then the
 *                                      Enhanced's entry, with the launch
 *                                      arguments whole (system/engine.h: none
 *                                      has been acted on yet)
 *
 * With both releases (XG_BOTH_RELEASES: the US and the Japanese discs) the
 * file holds four parts, each release's two engines, and the release comes
 * first:
 *
 *   XG_RELEASE_PICK=us|jp              the release to run, no question asked
 *                                      (a restart into the other release from
 *                                      the setup screen, engine.c)
 *   otherwise                          the US release's entry, which returns
 *                                      RELEASE_PASS before anything has
 *                                      started when the starting disc is a
 *                                      Japanese one (main.c); then the
 *                                      Japanese release's, the engine the one
 *                                      picked already (XG_ENGINE_PICK)
 *
 * The settings are read by the engines (system/settings.c), not here: this
 * file has no platform layer of its own.
 */
#include <stdlib.h>
#include <string.h>

#include "../system/engine.h"
#include "../system/env.h"

int xenogearsOriginalMain(int argc, char** argv);
int xenogearsEnhancedMain(int argc, char** argv);
#ifdef XG_BOTH_RELEASES
int xenogearsOriginalJpMain(int argc, char** argv);
int xenogearsEnhancedJpMain(int argc, char** argv);
#endif

static const char* const names[] = {"original", "enhanced"};

static int named(const char* s) {
    if (s == NULL) return -1;
    for (int e = 0; e < 2; e++) {
        const char* a = s;
        const char* b = names[e];
        while (*a != '\0' && *b != '\0' && (*a | 0x20) == *b) a++, b++;
        if (*a == '\0' && *b == '\0') return e;
    }
    return -1;
}

static void pick(int e) {
#ifdef _WIN32
    _putenv_s("XG_ENGINE_PICK", names[e]);
#else
    setenv("XG_ENGINE_PICK", names[e], 1);
#endif
}

static int run(int japanese, int e, int argc, char** argv) {
#ifdef XG_BOTH_RELEASES
    if (japanese) return e == ENGINE_ENHANCED ? xenogearsEnhancedJpMain(argc, argv) : xenogearsOriginalJpMain(argc, argv);
#else
    (void)japanese;
#endif
    return e == ENGINE_ENHANCED ? xenogearsEnhancedMain(argc, argv) : xenogearsOriginalMain(argc, argv);
}

#ifdef XG_BOTH_RELEASES
static void pickRelease(int japanese) {
#ifdef _WIN32
    _putenv_s("XG_RELEASE_PICK", japanese ? "jp" : "us");
#else
    setenv("XG_RELEASE_PICK", japanese ? "jp" : "us", 1);
#endif
}
#endif

int main(int argc, char** argv) {
    int japanese = 0;
#ifdef XG_BOTH_RELEASES
    const char* release = envText("XG_RELEASE_PICK");
    japanese = release != NULL && (release[0] | 0x20) == 'j';
#endif
    int e = named(envText("XG_ENGINE_PICK"));
    /* Each entry asked may hand over: to the other engine (ENGINE_PASS), to the other release (RELEASE_PASS),
     * before anything has started. An entry takes its own options off the arguments (netplay's): each one
     * asked gets a copy; each hand-over is said once at most. */
    char** copy = malloc(((size_t)argc + 1) * sizeof *copy);
    if (copy == NULL) return 1;
    int engineTried = e >= 0, releaseTried = 0;
    if (e < 0) e = ENGINE_ORIGINAL;
    for (;;) {
        memcpy(copy, argv, ((size_t)argc + 1) * sizeof *copy);
        int code = run(japanese, e, argc, copy);
        if (code == ENGINE_PASS && !engineTried) {
            engineTried = 1;
            e = ENGINE_ENHANCED;
            pick(e);
            continue;
        }
#ifdef XG_BOTH_RELEASES
        if (code == RELEASE_PASS && !releaseTried) {
            releaseTried = 1;
            japanese = !japanese;
            pickRelease(japanese);
            pick(e); /* the engine stays: the other release's parts ask no more */
            engineTried = 1;
            continue;
        }
#endif
        (void)releaseTried;
        free(copy);
        return code == ENGINE_PASS || code == RELEASE_PASS ? 1 : code;
    }
}
