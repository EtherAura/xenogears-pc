// The viewers' commands (viewer.h): each viewer's verb table, every verb's name, the argument it
// takes and its handler. XG_EXTRAS_SCRIPT's "do <verb> <argument>", the links between viewers
// (navigation.h) and the bookmarks a viewer restores (bookmarks.h) all go through it
// (xg-89ft.50):
//
//   bool fieldVerb(const Args& a) { loadField(a.i()); return S->field != nullptr; }
//   const Verb verbs[] = {
//       {kept::maps::field, fieldVerb},                  // one a bookmark keeps (bookmark_words.h)
//       {verb::info, infoVerb},                          // one every viewer spells the same way
//       {verbSpec("scale", args(integer(1, 16))), scaleVerb}, // the viewer's own
//   };
//
// The argument is read by its spec before the handler sees it: numbers in their range, a word of
// a list, the one boolean (parseBool: on/off, 1/0, true/false, yes/no), or free text. An argument
// that does not fit is refused, said on stderr, and the handler is not called. A bookmark keeps
// only the verbs bookmark_words.h lists for its viewer, each checked against the same spec (or,
// where a bookmark keeps a narrower form, that form).
//
// No ImGui here: the bookmark collection's test (test/bookmarktest.cpp) links this file alone.

#ifndef PORT_EXTRAS_VERBS_H
#define PORT_EXTRAS_VERBS_H

#include <cstddef>

namespace extras {

// One field of an argument; fields are separated by spaces.
struct ArgField {
    enum Kind : unsigned char { INT, HEX, REAL, WORD, BOOL };
    Kind kind = INT;
    double lo = 0, hi = 0;              // INT, HEX, REAL: the range, both ends included
    double fallback = 0;                // its value when it is left out (an optional field)
    const char* const* words = nullptr; // WORD: the words; a number's: words allowed instead of it
    unsigned char wordCount = 0;
    char prefix = 0;                    // a character the field starts with ("#12"), else 0
};

constexpr int maxArgFields = 6;

// What a verb takes: fields, the first `least` of them required; or free text (a name, a path:
// the handler reads it); or nothing (no fields).
struct ArgSpec {
    ArgField field[maxArgFields] = {};
    unsigned char count = 0;
    unsigned char least = 0;
    bool text = false;
};

constexpr ArgField integer(double lo, double hi) {
    ArgField f{};
    f.kind = ArgField::INT;
    f.lo = lo;
    f.hi = hi;
    return f;
}
constexpr ArgField hex(double lo, double hi) {
    ArgField f = integer(lo, hi);
    f.kind = ArgField::HEX;
    return f;
}
constexpr ArgField real(double lo, double hi) {
    ArgField f = integer(lo, hi);
    f.kind = ArgField::REAL;
    return f;
}
template <size_t N> constexpr ArgField word(const char* const (&words)[N], size_t count = N) {
    ArgField f{};
    f.kind = ArgField::WORD;
    f.words = words;
    f.wordCount = (unsigned char)(count < N ? count : N);
    return f;
}
constexpr ArgField boolean() {
    ArgField f{};
    f.kind = ArgField::BOOL;
    return f;
}
// Any whole number an int holds (the handler checks it).
constexpr ArgField anyInteger() { return integer(-2147483648.0, 2147483647.0); }
// A number, or one of these words in its place (Args::word says which).
template <size_t N> constexpr ArgField orWord(ArgField f, const char* const (&words)[N]) {
    f.words = words;
    f.wordCount = (unsigned char)N;
    return f;
}
// The field's value when it is left out.
constexpr ArgField otherwise(ArgField f, double fallback) {
    f.fallback = fallback;
    return f;
}
// The field written after this character ("#12").
constexpr ArgField prefixed(char c, ArgField f) {
    f.prefix = c;
    return f;
}

template <class... F> constexpr ArgSpec args(F... fields) {
    static_assert(sizeof...(F) <= maxArgFields, "too many argument fields");
    ArgSpec s{};
    const ArgField list[] = {fields...};
    for (size_t i = 0; i < sizeof...(F); i++) s.field[i] = list[i];
    s.count = s.least = (unsigned char)sizeof...(F);
    return s;
}
// `n` of the same field.
constexpr ArgSpec repeat(ArgField f, int n) {
    ArgSpec s{};
    for (int i = 0; i < n && i < maxArgFields; i++) s.field[i] = f;
    s.count = s.least = (unsigned char)(n < maxArgFields ? n : maxArgFields);
    return s;
}
// Only the first `least` fields required.
constexpr ArgSpec atLeast(ArgSpec s, int least) {
    s.least = (unsigned char)least;
    return s;
}
inline constexpr ArgSpec noArgs{};
inline constexpr ArgSpec anyText = [] {
    ArgSpec s{};
    s.text = true;
    s.least = 0;
    return s;
}();

// A verb's name and argument. `kept`: the narrower form a bookmark keeps (bookmark_words.h),
// where `narrower`; else a bookmark keeps what the verb takes.
struct VerbSpec {
    const char* name = nullptr;
    ArgSpec args{};
    bool narrower = false;
    ArgSpec kept{};
};
constexpr VerbSpec verbSpec(const char* name, ArgSpec args) {
    VerbSpec v{};
    v.name = name;
    v.args = args;
    return v;
}
constexpr VerbSpec keptAs(VerbSpec v, ArgSpec kept) {
    v.narrower = true;
    v.kept = kept;
    return v;
}

// An argument as its spec read it.
struct Args {
    const char* text = "";             // as given
    int given = 0;                     // fields given
    double value[maxArgFields] = {};   // each field's number, a boolean's 0 or 1, a WORD's index; left out: its fallback
    int word[maxArgFields] = {};       // the word a field was given as (its index), -1: a number
    int i(int k = 0) const { return (int)value[k]; }
    float f(int k = 0) const { return (float)value[k]; }
    bool on(int k = 0) const { return value[k] != 0; }
};

// The one boolean of the viewers' commands and the bookmarks: on, 1, true, yes / off, 0, false, no.
bool parseBool(const char* s, bool* on);
// `arg` read by `spec` into `out`: false when it does not fit.
bool readArgs(const ArgSpec& spec, const char* arg, Args& out);
bool sameArgs(const ArgSpec& a, const ArgSpec& b);
// What a bookmark may keep of a verb (its narrower form, where it has one).
inline const ArgSpec& keptArgs(const VerbSpec& v) { return v.narrower ? v.kept : v.args; }

using VerbHandler = bool (*)(const Args& a);
struct Verb {
    VerbSpec spec;
    VerbHandler run;
};

// A viewer's verb table (viewer.h Viewer::verbs). `others`: verbs it does not list, passed on
// (the visual library passes them to the page it shows); nullptr: none.
struct Verbs {
    const Verb* at = nullptr;
    size_t count = 0;
    bool (*others)(const char* cmd, const char* arg) = nullptr;
    constexpr Verbs() = default;
    template <size_t N>
    constexpr Verbs(const Verb (&verbs)[N], bool (*passOn)(const char*, const char*) = nullptr)
        : at(verbs), count(N), others(passOn) {}
};
const Verb* findVerb(const Verbs& verbs, const char* name);
// `cmd arg` by `viewer`'s verbs: true when a handler took it. False: no such verb (and nothing to
// pass it on to), an argument that does not fit (said on stderr) or the handler refused it.
bool runVerb(const Verbs& verbs, const char* viewer, const char* cmd, const char* arg);

// The verbs several viewers have, spelt the same way (each viewer handles them its own way).
namespace verb {
// "focus [on|off]": the focused view (viewer.h) opened or closed; focusVerb below.
inline constexpr VerbSpec focus = verbSpec("focus", atLeast(args(otherwise(boolean(), 1)), 0));
inline constexpr VerbSpec image = verbSpec("image", anyText);           // a disc image's path
inline constexpr VerbSpec disc = verbSpec("disc", args(integer(1, 99))); // a disc by its number
inline constexpr VerbSpec info = verbSpec("info", noArgs);              // what is shown, on stderr
inline constexpr VerbSpec play = verbSpec("play", noArgs);
inline constexpr VerbSpec pause = verbSpec("pause", noArgs);
inline constexpr VerbSpec toggle = verbSpec("toggle", noArgs); // play or pause
inline constexpr VerbSpec fit = verbSpec("fit", noArgs);       // the picture fitted to its window
inline constexpr VerbSpec step = verbSpec("step", atLeast(args(otherwise(integer(0, 1000000), 1)), 0)); // n (1) ticks
inline constexpr VerbSpec page = verbSpec("page", args(integer(-1, 1))); // L1/R1: the previous (-1) or next (1) tab
inline constexpr VerbSpec wait = verbSpec("wait", noArgs);     // the disc scan finished now
inline constexpr VerbSpec options = verbSpec("options", noArgs); // the footer's Options
// "tab <id>", "section <id>", "export <what>": the viewer's own words.
template <size_t N> constexpr VerbSpec tab(const char* const (&ids)[N]) { return verbSpec("tab", args(word(ids))); }
template <size_t N> constexpr VerbSpec section(const char* const (&ids)[N]) {
    return verbSpec("section", args(word(ids)));
}
template <size_t N> constexpr VerbSpec exportAs(const char* const (&what)[N]) {
    return verbSpec("export", args(word(what)));
}
} // namespace verb

// The shared focus verb's handler: `set` the viewer's focused view on or off; taken when it is
// then as asked (`is`).
template <void (*set)(bool), bool (*is)()> bool focusVerb(const Args& a) {
    set(a.on());
    return is() == a.on();
}

} // namespace extras

#endif
