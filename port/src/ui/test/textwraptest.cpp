// textWrapCut (ui/textwrap.h, xg-em4y): Japanese lines break between characters,
// never before 、。」 small kana or ー, never after 「（, a long word's cut included.
// Widths here: ASCII 1, everything else 2 (half and full width).
#include "ui/textwrap.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static int checks, failed;

static void require(bool good, const char* what) {
    ++checks;
    if (!good) {
        ++failed;
        std::fprintf(stderr, "textwrap check %d failed: %s\n", checks, what);
    }
}

static float advance(unsigned c, void*) {
    return c < 0x80 ? 1.0f : 2.0f;
}

// textWrapCut for the menus' loop. The loop goes on by a character where a cut does not
// advance, so that textWrapCut always does is checked here.
static auto wrapCut(const char* text, float width) {
    return [text, width](const char* p, const char* lineEnd) {
        const char* cut = textWrapCut(p, lineEnd, width, advance, nullptr);
        if (cut <= p) {
            char what[512];
            std::snprintf(what, sizeof what, "\"%s\" at %g makes progress", text, width);
            require(false, what);
        }
        return cut;
    };
}

// The lines of the menus' own loop, textEachLine.
template <typename Cut> static std::vector<std::string> linesOf(const char* text, const char* end, Cut cut) {
    std::vector<std::string> out;
    textEachLine(text, end, cut, [&out](const char* a, const char* b) { out.emplace_back(a, b); });
    return out;
}

// The lines textLines would draw.
static std::vector<std::string> wrap(const char* text, float width) {
    return linesOf(text, text + std::strlen(text), wrapCut(text, width));
}

static std::string joined(const std::vector<std::string>& lines) {
    std::string s;
    for (size_t i = 0; i < lines.size(); i++) s += (i ? "|" : "") + lines[i];
    return s;
}

static void expect(const char* text, float width, const char* want) {
    std::string got = joined(wrap(text, width));
    char what[512];
    std::snprintf(what, sizeof what, "\"%s\" at %g: got \"%s\", want \"%s\"", text, width, got.c_str(), want);
    require(got == want, what);
}

static auto wrapPathCut(const char* text, float width) {
    return [text, width](const char* p, const char* lineEnd) {
        const char* cut = textWrapPathCut(p, lineEnd, width, advance, nullptr);
        if (cut <= p) {
            char what[512];
            std::snprintf(what, sizeof what, "path \"%s\" at %g makes progress", text, width);
            require(false, what);
        }
        return cut;
    };
}

static void expectPath(const char* text, float width, const char* want) {
    std::string got = joined(linesOf(text, text + std::strlen(text), wrapPathCut(text, width)));
    char what[512];
    std::snprintf(what, sizeof what, "path \"%s\" at %g: got \"%s\", want \"%s\"", text, width, got.c_str(), want);
    require(got == want, what);
}

// The one text wrappedText would draw.
static void expectJoined(const char* text, float width, const char* want) {
    std::string got = textJoinLines(text, text + std::strlen(text), wrapCut(text, width));
    char what[512];
    std::snprintf(what, sizeof what, "\"%s\" at %g joined: got \"%s\", want \"%s\"", text, width, got.c_str(), want);
    require(got == want, what);
}

// The lines of [text, end) with a cut that never advances.
static void expectStuck(const char* text, const char* end, const char* want) {
    std::string got = joined(linesOf(text, end, [](const char* p, const char*) { return p; }));
    char what[512];
    std::snprintf(what, sizeof what, "no cut: got \"%s\", want \"%s\"", got.c_str(), want);
    require(got == want, what);
}

static bool startsWith(const std::string& s, const char* prefix) {
    return s.compare(0, std::strlen(prefix), prefix) == 0;
}

static bool endsWith(const std::string& s, const char* suffix) {
    size_t n = std::strlen(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

int main() {
    // The stop does not begin a line: the character before it goes along.
    expect("あいうえお。かきくけこ", 10, "あいうえ|お。かきく|けこ");
    expect("あいうえ、おかきくけこ", 8, "あいう|え、おか|きくけこ");
    // Brackets: 「 does not end a line, 」 does not begin one.
    expect("あいう「えお」かき", 8, "あいう|「えお」|かき");
    expect("あ「いう」", 6, "あ「い|う」"); // 「 stays with い
    // Small kana and the long-vowel mark stay with what comes before.
    expect("あいうきょう", 8, "あいう|きょう");
    expect("あいうえコーヒー", 10, "あいうえ|コーヒー");
    // An ASCII word inside Japanese breaks before or after it, not stranded:
    // "ゲームはGitHubの" fits 14 to the end of GitHub.
    expect("ゲームはGitHubの最新", 14, "ゲームはGitHub|の最新");
    expect("ゲームはGitHubの最新", 10, "ゲームは|GitHubの最|新");
    // Spaces still break, and are left out at the cut.
    expect("あい GitHub うえ", 10, "あい|GitHub う|え");
    // A word wider than the line is cut where it overflows; a line holds one character at least.
    expect("abcdefghij", 4, "abcd|efgh|ij");
    expect("あい", 1, "あ|い");
    // The marks around such a word keep their rule: its last character goes along with
    // a stop or a closing bracket, an opening bracket goes to the next line.
    expect("abcdefgh。い", 8, "abcdefg|h。い");
    expect("abcdefgh)。い", 9, "abcdefg|h)。い");
    expect("abcd(efghあ", 5, "abcd|(efgh|あ");
    expect("abcdefghijあ", 4, "abcd|efgh|ijあ");
    expect("あ。", 2, "あ|。"); // too narrow for the rule
    // An indent stays with its word, and is no place to break.
    expect("  abcdefghに", 8, "  abcdef|ghに");
    for (int w = 1; w <= 6; w++) {
        std::string kept;
        for (auto& l : wrap("  設定", (float)w)) {
            for (char c : l) if (c != ' ') kept += c;
        }
        char what[128];
        std::snprintf(what, sizeof what, "\"  設定\" at %d keeps both characters: got \"%s\"", w, kept.c_str());
        require(kept == "設定", what);
    }
    // Line ends in the text.
    expect("あい\nうえ", 20, "あい|うえ");
    expect("あ\n\nい", 20, "あ||い");
    expect("あ\n\nい", 9, "あ||い");
    expect("あい\n", 9, "あい"); // no line after the last '\n'
    // Joined again, the blank lines stay, the leading ones too.
    expectJoined("\nあい", 9, "\nあい");
    expectJoined("\n\nあい", 9, "\n\nあい");
    expectJoined("あ\n\nい", 9, "あ\n\nい");
    expectJoined("あい\n", 9, "あい");
    // A tab at a cut is left out as a space is; elsewhere it stays.
    expect("あい\tうえ", 4, "あい|うえ");
    expect("あい \t うえ", 4, "あい|うえ");
    expect("あい\tうえ", 20, "あい\tうえ");
    expect("\tあ\n\tい", 20, "\tあ|\tい");
    // A cut that never advances: a whole character to a line, and a damaged or cut-off
    // one byte by byte, never past the end.
    const char* sizes = "aé\nあ𠀀";
    expectStuck(sizes, sizes + std::strlen(sizes), "a|é|あ|𠀀");
    const char* damaged = "\x81\xE3" "aあ";
    expectStuck(damaged, damaged + std::strlen(damaged), "\x81|\xE3|a|あ");
    const char* whole = "あい";
    expectStuck(whole, whole + 5, "あ|\xE3|\x81"); // い without its last byte
    // ASCII alone: words at spaces.
    expect("hello world foo", 11, "hello world|foo");
    require(!textHasCjk("hello, world", "hello, world" + 12), "ASCII is not CJK");
    const char* ja = "設定";
    require(textHasCjk(ja, ja + std::strlen(ja)), "kanji are CJK");

    // Every width for the question's Japanese text (the case that showed the bug): no line
    // begins with a stop, a closing bracket or a small kana, none ends on an opening bracket,
    // and none is wider than the width unless it is one character.
    const char* question = "ゲームは GitHub に最新リリースの小さな署名付きファイルを尋ねます。あなたについての情報は"
                           "送られません。新しいバージョンは画面の隅と「F1、システム、アップデート」に表示され、"
                           "そこで変更できます。";
    const char* banned[] = {"、", "。", "」", "ー", "ょ", "ッ", "）"};
    for (int w = 4; w <= 60; w++) {
        auto lines = wrap(question, (float)w);
        for (size_t i = 0; i < lines.size(); i++) {
            const std::string& l = lines[i];
            float used = 0;
            int chars = 0;
            for (size_t k = 0; k < l.size();) {
                unsigned char b = (unsigned char)l[k];
                size_t n = b < 0x80 ? 1 : (b >> 5) == 6 ? 2 : (b >> 4) == 14 ? 3 : 4;
                used += b < 0x80 ? 1.0f : 2.0f;
                chars++;
                k += n;
            }
            char what[256];
            std::snprintf(what, sizeof what, "width %d line %zu \"%s\" fits", w, i, l.c_str());
            require(used <= w || chars == 1 || (!l.empty() && l.back() == ' '), what);
            if (i > 0) {
                for (const char* b : banned) {
                    std::snprintf(what, sizeof what, "width %d line %zu \"%s\" does not begin with %s", w, i, l.c_str(), b);
                    require(!startsWith(l, b), what);
                }
            }
            std::snprintf(what, sizeof what, "width %d line %zu \"%s\" does not end with 「", w, i, l.c_str());
            require(i + 1 == lines.size() || !endsWith(l, "「"), what);
        }
        std::string all;
        for (auto& l : lines) all += l;
        std::string want;
        for (const char* p = question; *p; p++) if (*p != ' ') want += *p;
        std::string got;
        for (char c : all) if (c != ' ') got += c;
        char what[64];
        std::snprintf(what, sizeof what, "width %d keeps every character", w);
        require(got == want, what);
    }
    // Path wrapping: break after / or \ where one fits, never mid-name ("setting|s.ini"
    // or "/home/player/.|local"), falling back to word/CJK/char wrap for segments wider than the line.
    expectPath("/var/games/xenogears/saves/settings.ini", 34, "/var/games/xenogears/saves/|settings.ini");
    expectPath("/var/games/xenogears/saves/settings.ini", 40, "/var/games/xenogears/saves/settings.ini");
    expectPath("/home/player/.local/share/Xenogears/discs/Xenogears (USA) (Disc 1)/Xenogears (USA) (Disc 1).cue",
               34,
               "/home/player/.local/share/|Xenogears/discs/|Xenogears (USA) (Disc 1)/|Xenogears (USA) (Disc 1).cue");
    expectPath("/home/player/.local/settings.ini", 14, "/home/player/|.local/|settings.ini");
    expectPath("C:\\Users\\player\\Documents\\settings.ini", 20, "C:\\Users\\player\\|Documents\\|settings.ini");
    // A leading separator alone is not a break point: a huge first segment wraps normally.
    expectPath("/superlongfoldername/a.bin", 10, "/superlong|foldername|/a.bin");
    // A filename with spaces wider than the line breaks at spaces once no separator fits.
    expectPath("/a/Xenogears (USA) (Disc 1).cue", 18, "/a/|Xenogears (USA)|(Disc 1).cue");
    // CJK path breaks at / where in reach, and falls back to CJK wrap inside a long folder name.
    expectPath("/home/ゼノギアス/ディスク.cue", 16, "/home/|ゼノギアス/|ディスク.cue");

    std::printf("textwraptest: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
