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
 *                                      Enhanced's entry, same arguments
 *
 * The settings are read by the engines (system/settings.c), not here: this
 * file has no platform layer of its own.
 */
#include <stdlib.h>
#include <string.h>

#include "../system/engine.h"

int xenogearsOriginalMain(int argc, char** argv);
int xenogearsEnhancedMain(int argc, char** argv);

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

static int run(int e, int argc, char** argv) {
    return e == ENGINE_ENHANCED ? xenogearsEnhancedMain(argc, argv) : xenogearsOriginalMain(argc, argv);
}

int main(int argc, char** argv) {
    int e = named(getenv("XG_ENGINE_PICK"));
    if (e >= 0) return run(e, argc, argv);
    /* An entry takes its own options off the arguments (netplay's): the first one asked gets a copy. */
    char** first = malloc(((size_t)argc + 1) * sizeof *first);
    if (first == NULL) return 1;
    memcpy(first, argv, ((size_t)argc + 1) * sizeof *first);
    int code = run(ENGINE_ORIGINAL, argc, first);
    free(first);
    if (code != ENGINE_PASS) return code;
    pick(ENGINE_ENHANCED);
    return run(ENGINE_ENHANCED, argc, argv);
}
