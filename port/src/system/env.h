#ifndef PORT_SYSTEM_ENV_H
#define PORT_SYSTEM_ENV_H

/*
 * The XG_* environment switches. Each one is in the registry,
 * port/src/system/env_switches.txt: its class (player, developer, test,
 * handoff, tool), its type and a line on what it does. tools/envcheck.py
 * (the envcheck gate) holds the sources to it: a name read anywhere is
 * registered, read through the accessor of its type, and a test hook only
 * through the envTest ones; `tools/envcheck.py --doc FILE` lists them.
 *
 * One reading per type, so two readers of a name never disagree:
 *
 *   type    accessor              the value read
 *   text    envText(name)         its text; NULL when unset or empty
 *   path    envText(name)         as text: a file or folder
 *   flag    envFlag(name)         0 when unset, empty, "0", "no", "off" or
 *                                 "false" (any case); 1 for anything else
 *           envFlagOr(name, def)  the same, but def when unset or empty
 *   level   envLevel(name)        the number it starts with (XG_CD_LOG=2);
 *                                 as envFlag when it starts with none
 *   int     envInt(name, def)     the decimal (or 0x hex) number it starts
 *                                 with; def when unset, empty or none
 *   number  envNumber(name, def)  the decimal fraction it starts with; def
 *                                 when unset, empty or none
 *
 *   envIntClamp(v, lo, hi)        an envInt's long brought into [lo, hi]
 *                                 before it goes into an int (reads nothing)
 *
 * Each has an ...Of(value) form for a value already read, for the readers
 * that take SDL's thread-safe copy of the environment (SDL_getenv) rather
 * than the C library's: envFlagOf(SDL_getenv("XG_HEADLESS")).
 *
 * Test hooks (class test: faults and fixtures only the tests ask for) are
 * read through envTestText, envTestFlag and envTestInt (and their Of forms).
 * A build without them (XG_TEST_HOOKS=0: every XG_DIST build, a build to hand
 * out) reads them as unset without looking, and the code behind them goes.
 */

#include <limits.h>
#include <stdlib.h>

#ifndef XG_TEST_HOOKS
#define XG_TEST_HOOKS 1
#endif

static inline int envSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

/* Equal to word (lower case), ignoring case and surrounding white space. */
static inline int envWord(const char* s, const char* word) {
    while (envSpace(*s)) s++;
    for (; *word != '\0'; s++, word++) {
        char c = *s >= 'A' && *s <= 'Z' ? (char)(*s - 'A' + 'a') : *s;
        if (c != *word) return 0;
    }
    while (envSpace(*s)) s++;
    return *s == '\0';
}

static inline const char* envTextOf(const char* value) {
    return value != NULL && value[0] != '\0' ? value : NULL;
}

static inline int envFlagValue(const char* value, int def) {
    if (value == NULL || value[0] == '\0') return def;
    return !(envWord(value, "0") || envWord(value, "no") || envWord(value, "off") || envWord(value, "false"));
}

static inline int envFlagOf(const char* value) { return envFlagValue(value, 0); }
static inline int envFlagOrOf(const char* value, int def) { return envFlagValue(value, def); }

/* The number value starts with (after white space and a sign): 1 and *out when there is one. */
static inline int envLeadingInt(const char* value, long* out) {
    char* end;
    const char* s = value;
    while (envSpace(*s)) s++;
    const char* digits = s + (*s == '-' || *s == '+');
    int hex = digits[0] == '0' && (digits[1] == 'x' || digits[1] == 'X');
    long v = strtol(s, &end, hex ? 16 : 10);
    if (end == s || (hex && end <= digits + 2)) return 0;
    *out = v;
    return 1;
}

static inline long envIntOf(const char* value, long def) {
    long v;
    return value != NULL && value[0] != '\0' && envLeadingInt(value, &v) ? v : def;
}

/* v within [lo, hi] (lo <= hi), so a long wider than int never wraps when
 * it is narrowed: lo below, hi above, else v itself. */
static inline int envIntClamp(long v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return (int)v;
}

static inline long envLevelOf(const char* value) {
    long v;
    if (value == NULL || value[0] == '\0') return 0;
    return envLeadingInt(value, &v) ? v : envFlagOf(value);
}

static inline double envNumberOf(const char* value, double def) {
    if (value == NULL || value[0] == '\0') return def;
    char* end;
    double v = strtod(value, &end);
    return end != value ? v : def;
}

static inline const char* envText(const char* name) { return envTextOf(getenv(name)); }
static inline int envFlag(const char* name) { return envFlagOf(getenv(name)); }
static inline int envFlagOr(const char* name, int def) { return envFlagOrOf(getenv(name), def); }
static inline long envLevel(const char* name) { return envLevelOf(getenv(name)); }
static inline long envInt(const char* name, long def) { return envIntOf(getenv(name), def); }
static inline double envNumber(const char* name, double def) { return envNumberOf(getenv(name), def); }

#if XG_TEST_HOOKS
#define envTestText(name) envText(name)
#define envTestFlag(name) envFlag(name)
#define envTestInt(name, def) envInt(name, def)
#define envTestTextOf(value) envTextOf(value)
#define envTestFlagOf(value) envFlagOf(value)
#define envTestIntOf(value, def) envIntOf(value, def)
#else
#define envTestText(name) ((const char*)NULL)
#define envTestFlag(name) 0
#define envTestInt(name, def) (def)
#define envTestTextOf(value) ((const char*)NULL)
#define envTestFlagOf(value) 0
#define envTestIntOf(value, def) (def)
#endif

#endif /* PORT_SYSTEM_ENV_H */
