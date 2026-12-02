// The viewers' verbs (verbs.h): arguments read by their specs, the one boolean, the dispatch.
#include "verbs.h"

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace extras {

bool parseBool(const char* s, bool* on) {
    static const char* const yes[] = {"on", "1", "true", "yes"};
    static const char* const no[] = {"off", "0", "false", "no"};
    for (int i = 0; i < 4; i++) {
        if (strcmp(s, yes[i]) == 0) return *on = true, true;
        if (strcmp(s, no[i]) == 0) return *on = false, true;
    }
    return false;
}

namespace {

int wordIndex(const ArgField& f, const char* token, size_t length) {
    for (int w = 0; w < f.wordCount; w++)
        if (strlen(f.words[w]) == length && strncmp(f.words[w], token, length) == 0) return w;
    return -1;
}

// One field from `token` (`length` bytes, no space in it).
bool readField(const ArgField& f, const char* token, size_t length, double& value, int& word) {
    if (f.prefix != 0) {
        if (length < 2 || token[0] != f.prefix) return false;
        token++;
        length--;
    }
    word = wordIndex(f, token, length);
    if (word >= 0) {
        value = f.kind == ArgField::WORD ? word : 0;
        return true;
    }
    if (f.kind == ArgField::WORD) return false;
    char buffer[64];
    if (length >= sizeof buffer) return false;
    memcpy(buffer, token, length);
    buffer[length] = '\0';
    if (f.kind == ArgField::BOOL) {
        bool on = false;
        if (!parseBool(buffer, &on)) return false;
        value = on;
        return true;
    }
    char* end = nullptr;
    errno = 0;
    double n = f.kind == ArgField::REAL ? strtod(buffer, &end)
                                        : (double)strtoll(buffer, &end, f.kind == ArgField::HEX ? 16 : 10);
    if (end == buffer || *end != '\0' || errno != 0 || !std::isfinite(n) || n < f.lo || n > f.hi) return false;
    value = n;
    return true;
}

} // namespace

bool readArgs(const ArgSpec& spec, const char* arg, Args& out) {
    out = Args();
    out.text = arg;
    for (int k = 0; k < maxArgFields; k++) {
        out.value[k] = spec.field[k].fallback;
        out.word[k] = -1;
    }
    if (spec.text) return true;
    const char* p = arg;
    for (int k = 0; k < spec.count; k++) {
        while (*p == ' ') p++;
        if (*p == '\0') return k >= spec.least;
        size_t length = strcspn(p, " ");
        if (!readField(spec.field[k], p, length, out.value[k], out.word[k])) return false;
        out.given = k + 1;
        p += length;
    }
    while (*p == ' ') p++;
    return *p == '\0';
}

bool sameArgs(const ArgSpec& a, const ArgSpec& b) {
    if (a.count != b.count || a.least != b.least || a.text != b.text) return false;
    for (int k = 0; k < a.count; k++) {
        const ArgField &x = a.field[k], &y = b.field[k];
        if (x.kind != y.kind || x.lo != y.lo || x.hi != y.hi || x.fallback != y.fallback || x.words != y.words ||
            x.wordCount != y.wordCount || x.prefix != y.prefix)
            return false;
    }
    return true;
}

const Verb* findVerb(const Verbs& verbs, const char* name) {
    for (size_t i = 0; i < verbs.count; i++)
        if (strcmp(verbs.at[i].spec.name, name) == 0) return &verbs.at[i];
    return nullptr;
}

bool runVerb(const Verbs& verbs, const char* viewer, const char* cmd, const char* arg) {
    const Verb* v = findVerb(verbs, cmd);
    if (v == nullptr) return verbs.others != nullptr && verbs.others(cmd, arg);
    Args a;
    if (!readArgs(v->spec.args, arg, a)) {
        fprintf(stderr, "extras: %s: %s '%s': not an argument it takes\n", viewer, cmd, arg);
        return false;
    }
    return v->run(a);
}

} // namespace extras
