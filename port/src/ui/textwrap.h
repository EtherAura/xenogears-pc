// Line breaking for the menus' Japanese (and other CJK) text (xg-em4y).
//
// ImGui's word wrap takes a run of characters without a space as one word: in
// Japanese, a whole sentence. It breaks such a run only where it overflows, so a
// line can begin with 。 or 、, and an ASCII word before Japanese ("GitHub に")
// can be left alone on its line. textWrapCut breaks as Japanese text does: between
// any two characters when either is CJK, at spaces as before, and never before a
// character that may not begin a line (、。」 small kana, ー ...) nor after one that
// may not end it (「（ ...), the common rules of JIS X 4051. Spaces that begin a line
// are its indent, not a place to break. A line with no such place (a word longer than
// the line) is cut inside the word, at the last place that keeps the rule for those
// characters; only a line too narrow for that is cut where it overflows. A line holds
// at least one character (an indent alone, if nothing fits after it), so it always
// makes progress.
//
// textEachLine is the loop that turns a text into lines with such a cut (or ImGui's),
// textJoinLines the same lines as one text. Neither needs ImGui: the test runs them too.
#pragma once

#include <cstddef>
#include <cstring>
#include <string>

// True when [text, end) holds a CJK character (the menus then use textWrapCut).
bool textHasCjk(const char* text, const char* end);

// Where the line starting at text ends: the first byte not on it (a space or tab, which
// textEachLine skips, or the next line's first character), at most end; '\n' ends a
// line too. advance(c, ctx) is a character's width; width the line's.
const char* textWrapCut(const char* text, const char* end, float width, float (*advance)(unsigned c, void* ctx),
                        void* ctx);

// Where a file or folder path line starting at text ends: right after the last separator
// ('/' or '\\') that fits within width (after at least one non-separator character, so a
// leading "/" is never left alone), else falls back to textWrapCut when a single segment
// is wider than the line.
const char* textWrapPathCut(const char* text, const char* end, float width, float (*advance)(unsigned c, void* ctx),
                            void* ctx);

// The end of the UTF-8 character at s (s < end), at most end; a byte that starts no
// whole character counts as one.
const char* textCharEnd(const char* s, const char* end);

// The lines [text, end) breaks into, each given to line(begin, end). A paragraph ends at
// '\n' (one that ends the text adds no line); a blank one is an empty line. cut(p, lineEnd)
// is where the line starting at p ends, lineEnd its paragraph's end; where it does not
// advance, the line is one character. Spaces and tabs after a cut are skipped.
template <typename Cut, typename Line> void textEachLine(const char* text, const char* end, Cut cut, Line line) {
    for (const char* p = text; p < end;) {
        const char* nl = (const char*)std::memchr(p, '\n', (size_t)(end - p));
        const char* lineEnd = nl != nullptr ? nl : end;
        if (p == lineEnd) line(p, p);
        while (p < lineEnd) {
            const char* to = cut(p, lineEnd);
            if (to <= p) to = textCharEnd(p, lineEnd);
            line(p, to);
            p = to;
            while (p < lineEnd && (*p == ' ' || *p == '\t')) p++;
        }
        p = nl != nullptr ? nl + 1 : end;
    }
}

// Those lines as one text, a '\n' between each two: blank ones stay, the first too.
template <typename Cut> std::string textJoinLines(const char* text, const char* end, Cut cut) {
    std::string lines;
    bool first = true;
    textEachLine(text, end, cut, [&lines, &first](const char* a, const char* b) {
        if (!first) lines += '\n';
        first = false;
        lines.append(a, b);
    });
    return lines;
}
