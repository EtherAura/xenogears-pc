// "Report a problem": the bug report form's address with what the game knows filled in, the last crash read from a
// log, and the copies of the logs that go with a report. No ImGui, no SDL and no game code, so that its test
// (test/reportformtest.cpp) runs this same code.
//
// The address reaches the form's site as soon as a browser opens it, and a report is public. So it takes only
// ReportFacts, each fact cleaned here whatever it holds: no path and no parameter of its own is left in it. A name (a
// player's, a file's, a mod's, a pack's, a shader preset's) or a network address is not to be given to it at all.

#ifndef PORT_UI_REPORTFORM_H
#define PORT_UI_REPORTFORM_H

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "browse_path.h"

extern "C" {
#include "system/logaddress.h"
}

namespace menu {

// ---- the form's address -------------------------------------------------------------------------

constexpr char REPORT_FORM[] = "https://github.com/EtherAura/xenogears-pc/issues/new?template=bug_report.yml";
constexpr char REPORT_FORM_TO_TYPE[] = "github.com/EtherAura/xenogears-pc/issues/new/choose"; // the form, not filled in
constexpr char REPORTS_SO_FAR[] = "https://github.com/EtherAura/xenogears-pc/issues?q=is%3Aissue+label%3Abug";

// What the address fills in, in its order: the report's title, then the form's fields by their ids there. Copies of
// the game keep sending these, so the form never renames one. Its field "what" is the player's own to write.
constexpr const char* REPORT_IDS[] = {"title", "commit", "version", "engine", "system", "settings", "log"};

constexpr size_t REPORT_LIMIT = 1800;   // bytes: every system opens such an address, and the site's sign-in keeps it
constexpr int REPORT_QR_VERSION = 20;   // the QR code's size, 97 x 97 squares: more are hard to read with a phone
constexpr size_t REPORT_QR_LIMIT = 858; // and the most bytes that one holds

// Always in English, whatever the menu's language.
struct ReportFacts {
    std::string title;                 // a crash's (readCrash)
    std::string commit;                // the port's version: "2026.12.24.0 (tarball)", "development build 451de04"
    std::string version;               // the disc: "US (SLUS-00664), disc 1"
    std::string engine;                // "Original", "Enhanced"
    std::string system;                // system/sysinfo.h's line
    std::string preset;                // the active preset's name, "" for none
    std::vector<std::string> settings; // the changed ones, "key=value" each (options.h changedList)
    std::vector<std::string> crash;    // a crash's first lines (readCrash)
    std::vector<std::string> calls;    // and its calls, the innermost first
};

inline bool reportLetter(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

// A fact in plain words, at most `most` characters: English letters, digits and a few marks stay, letters of other
// scripts go, everything else ("/", "@", "&", "%", a line's end...) is a space, and there is one space at a time.
inline std::string plainWords(std::string text, size_t most) {
    for (const char* mark : {"(R)", "(r)", "(TM)", "(tm)"}) {
        for (size_t at; (at = text.find(mark)) != std::string::npos;) text.erase(at, strlen(mark));
    }
    std::string out;
    for (char c : text) {
        if (c & 0x80) continue;
        if (!reportLetter(c) && std::string_view(".,:;()+_=-#'").find(c) == std::string_view::npos) c = ' ';
        if (c != ' ' || (!out.empty() && out.back() != ' ')) out += c;
    }
    out.resize(std::min(out.size(), most));
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// Text as a value in the address: a space is "+", and what is neither a letter nor one of a few marks is "%2F".
inline std::string addressEncoded(const std::string& text) {
    static const char digits[] = "0123456789ABCDEF";
    std::string out;
    for (char c : text) {
        if (c == ' ') {
            out += '+';
        } else if (reportLetter(c) || std::string_view("-._~,:").find(c) != std::string_view::npos) {
            out += c;
        } else {
            out += '%';
            out += digits[(c >> 4) & 15];
            out += digits[c & 15];
        }
    }
    return out;
}

// The address with all of `f` (`left`: how many settings are not in it).
inline std::string filledForm(const ReportFacts& f, size_t left) {
    std::string settings, log;
    for (const std::string& line : f.settings) settings += (settings.empty() ? "" : "\n") + line;
    if (left > 0) settings += "\nand " + std::to_string(left) + " more in report.txt";
    for (const std::string& line : f.crash) log += (log.empty() ? "" : "\n ") + line;
    for (const std::string& line : f.calls) log += "\n" + line;

    const std::string* const values[] = {&f.title, &f.commit, &f.version, &f.engine, &f.system, &settings, &log};
    static_assert(sizeof values / sizeof values[0] == sizeof REPORT_IDS / sizeof REPORT_IDS[0], "a value for each id");
    std::string address = REPORT_FORM;
    for (size_t i = 0; i < sizeof values / sizeof values[0]; i++) {
        if (!values[i]->empty()) address += std::string("&") + REPORT_IDS[i] + "=" + addressEncoded(*values[i]);
    }
    return address;
}

// The form's address with the facts filled in, at most `limit` bytes (REPORT_LIMIT, REPORT_QR_LIMIT). While it is
// longer, what tells the least goes: the report's files have it.
inline std::string reportAddress(ReportFacts f, size_t limit) {
    f.title = plainWords(f.title, 120);
    f.commit = plainWords(f.commit, 60);
    f.version = plainWords(f.version, 64);
    f.engine = plainWords(f.engine, 20);
    f.system = plainWords(f.system, 200);
    f.settings.insert(f.settings.begin(), "Preset: " + (f.preset.empty() ? "none" : f.preset));
    for (std::string& line : f.settings) line = plainWords(line, 80);
    for (std::string& line : f.crash) line = plainWords(line, 160);
    for (std::string& line : f.calls) line = plainWords(line, 160);
    for (size_t left = 0;;) {
        std::string address = filledForm(f, left);
        if (address.size() <= limit) return address;
        if (f.calls.size() > 3) {
            f.calls.pop_back();
        } else if (f.settings.size() > 1) {
            f.settings.pop_back();
            left++;
        } else if (f.calls.size() > 1) {
            f.calls.pop_back();
        } else if (f.system.size() > 120) {
            f.system = plainWords(f.system, 120);
        } else if (!f.crash.empty() || !f.calls.empty()) {
            f.crash.clear();
            f.calls.clear();
        } else if (!f.title.empty()) {
            f.title.clear();
        } else if (!f.system.empty()) { // only when nearly every character takes three bytes: no real facts do
            f.settings.clear();
            left = 0;
            f.system.clear();
        } else {
            return address;
        }
    }
}

// ---- the last crash in a log --------------------------------------------------------------------

// A call's line without its first spaces: "#00 pc 00000000001a2b3c  xenogears (BuildId: 8f1c...)".
struct CrashCall {
    std::string number, address; // "00", "1a2b3c"
    std::string file, rest;      // "xenogears", " (BuildId: 8f1c...)"
};

inline bool readCrashCall(const std::string& line, CrashCall& call) {
    char number[8], address[20], file[200];
    int read = 0;
    if (sscanf(line.c_str(), "#%7[0-9] pc %16[0-9a-f] %199[^ ]%n", number, address, file, &read) != 3) return false;
    const char* digits = address;
    while (digits[0] == '0' && digits[1] != '\0') digits++;
    call = {number, digits, file, line.substr(read)};
    return true;
}

// Why the game crashed, in a word or two, from the crash's first line: "SIGSEGV (a bad memory access) at...",
// "exception 0xc0000005 (access violation) reading...", "abort, on...".
inline std::string crashReason(const std::string& line) {
    if (line.compare(0, 3, "SIG") == 0) return line.substr(0, line.find_first_of(" ,"));
    const size_t open = line.find('('), close = line.find(')', open);
    if (close != std::string::npos) return line.substr(open + 1, close - open - 1);
    return line.substr(0, line.find(','));
}

// The last crash in a log (system/crashlog.c writes it): its first line without the mark, then its other lines without
// their four spaces. Whole lines only, as the last one of a file cut off can be half a call. None without a crash.
inline std::vector<std::string> lastCrash(const std::string& log) {
    static const std::string mark = "xenogears: the game crashed: ", end = "xenogears: the end of the crash";
    std::vector<std::string> lines;
    size_t at = log.rfind(mark);
    while (at != std::string::npos && at > 0 && log[at - 1] != '\n') at = log.rfind(mark, at - 1);
    if (at == std::string::npos) return lines;
    for (size_t from = at + mark.size(), to; (to = log.find('\n', from)) != std::string::npos; from = to + 1) {
        std::string line = log.substr(from, to - from);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line == end) break;
        if (lines.empty()) lines.push_back(line);
        else if (line.compare(0, 4, "    ") == 0) lines.push_back(line.substr(4)); // not another thread's message
    }
    return lines;
}

// A log's last crash into `f`: its title, its first lines and six calls, and what crashed. That comes from the crash's
// own lines and not from the game that runs now: an update or another engine may lie between. False, and nothing
// changed, when the log holds no crash.
// id: the version and the place of the crash, "2026.12.24.0 xenogears+0x1a2b3c", which the same crash has again; ""
// when the log does not say.
inline bool readCrash(const std::string& log, ReportFacts& f, std::string& id) {
    static const char* const ownFiles[] = {"xenogears", "xenogears.exe", "xenogears-enhanced",
                                           "xenogears-enhanced.exe"};
    const std::vector<std::string> lines = lastCrash(log);
    if (lines.empty()) return false;
    f.crash = {lines[0]};
    f.calls.clear();
    std::vector<std::string> identified; // the files that have given their build ID: it is long, once is enough
    std::string own, first;              // the innermost call in the game's own file, and in any file
    for (size_t i = 1; i < lines.size(); i++) {
        CrashCall call;
        if (!readCrashCall(lines[i], call)) {
            // What ran and what it showed; not the C library's words, which can hold a path.
            if (f.crash.size() < 3 && lines[i].compare(0, 15, "the C library: ") != 0) f.crash.push_back(lines[i]);
            continue;
        }
        const std::string place = call.file + "+0x" + call.address;
        if (first.empty()) first = place;
        for (const char* file : ownFiles) {
            if (own.empty() && call.file == file) own = place;
        }
        if (f.calls.size() == 6) continue;
        if (std::find(identified.begin(), identified.end(), call.file) != identified.end()) {
            call.rest.resize(std::min(call.rest.size(), call.rest.find(" (BuildId: ")));
        }
        identified.push_back(call.file);
        f.calls.push_back("#" + call.number + " pc " + call.address + " " + call.file + call.rest);
    }

    const std::string& place = own.empty() ? first : own;
    f.title = "Crash: " + crashReason(f.crash[0]);
    if (!place.empty()) f.title += " in " + place;
    char mode[32], commit[100], region[8], engine[32], system[64];
    if (f.crash.size() > 2 && sscanf(f.crash[2].c_str(), "showing: %31[^,]", mode) == 1) {
        f.title += std::string(", ") + mode;
    }
    std::string release;
    if (f.crash.size() > 1 && sscanf(f.crash[1].c_str(), "%99[^,], %7[^,], the %31[^ ] engine, %63[^\n]", commit, region,
                                     engine, system) == 4) { // "2026.12.24.0 (tarball), US, the Enhanced engine, Linux"
        f.commit = commit;
        f.version = strcmp(region, "JP") == 0 ? "Japanese (SLPS-01160)" : "US (SLUS-00664)";
        f.engine = engine;
        release = f.commit.substr(0, f.commit.find(" ("));
        f.title += " (" + release + ", " + system + ")";
    }
    id = release.empty() || place.empty() ? "" : release + " " + place;
    return true;
}

// ---- a log's copy for a report ------------------------------------------------------------------

// The folder that a file is in; "" for a name alone.
inline std::string folderOf(const std::string& path, bool windows = WINDOWS_PATHS) {
    size_t n = path.size();
    while (n > 0 && !pathSeparator(path[n - 1], windows)) n--;
    return path.substr(0, n > 0 ? n - 1 : 0);
}

// Whether `folder` (not empty) stands in the text at `at`, and not another folder whose name only starts the same.
inline bool folderAt(const std::string& text, size_t at, const std::string& folder, bool windows) {
    if (text.size() - at < folder.size()) return false;
    if (at + folder.size() < text.size() && nameCharacter(text[at + folder.size()])) return false;
    for (size_t i = 0; i < folder.size(); i++) {
        char a = text[at + i], b = folder[i];
        if (windows) { // either slash, and capitals or not
            if (a == '/') a = '\\';
            if (b == '/') b = '\\';
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
        }
        if (a != b) return false;
    }
    return true;
}

// Whether a path starts at text[at]: on a drive ("D:\"), in the home folder ("~/", as the log has it), on a computer in
// the network ("\\", "//"), in any other folder ("/data/"), or in one that is left out already ("*/"). A file's address
// is a path ("file:///data/"), a web address is none.
inline bool pathAt(const std::string& text, size_t at) {
    const auto character = [&](size_t i) { return i < text.size() ? text[i] : ' '; };
    const auto after = [&](const char* word) {
        const size_t size = strlen(word);
        return at >= size && text.compare(at - size, size, word) == 0;
    };
    const char before = at > 0 ? text[at - 1] : ' ', c = text[at], next = character(at + 1);
    if (nameCharacter(before) || before == '~' || before == '*' || pathSeparator(before, true)) return false; // within one
    if (pathSeparator(c, true)) return pathSeparator(next, true) ? !after("http:") && !after("https:") : next != ' ';
    if (c == '~' || c == '*') return !nameCharacter(next);
    const bool letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
    return letter && next == ':' && pathSeparator(character(at + 2), true);
}

// Whether the slash at text[at] is one of the game's own words: they can follow a path in its line.
inline bool slashInWords(const std::string& text, size_t at) {
    for (const char* words : {".cue/.bin", "MODE1/", "MODE2/", "region (US/JP", "supported US/JP", "file/directory table"}) {
        const size_t before = strcspn(words, "/");
        if (at >= before && text.compare(at - before, strlen(words), words) == 0) return true;
    }
    return false;
}

// Where a line of an older release's log gives a name that is the player's or a friend's: what a controller calls itself
// (now its kind and its USB ids: "pad: port 1 is ps5 (054c:0ce6)"), or an online game's host. 0 in any other line.
inline size_t olderName(const std::string& line) {
    int at = 0;
    unsigned maker, model;
    if (sscanf(line.c_str(), "pad: port %*1d is %n%*31[a-z0-9] (%4x:%4x)", &at, &maker, &model) == 2) return 0;
    if (at == 0) sscanf(line.c_str(), "netplay: cannot resolve %n", &at);
    return at;
}

// A line with each path as "*" and its last name. A folder's name can hold nearly every character, so a path goes on to
// its line's end, and one in quotes to the line's last quote: rather too much of a line is left out than too little.
inline std::string shortenedLine(const std::string& line) {
    if (const size_t name = olderName(line)) return line.substr(0, name) + "*";
    std::string out;
    for (size_t at = 0; at < line.size(); at++) {
        if (pathAt(line, at)) {
            size_t last = line.size();
            if (at > 0 && (line[at - 1] == '"' || line[at - 1] == '\'') && line.rfind(line[at - 1]) > at) {
                last = line.rfind(line[at - 1]);
            }
            while (last > at && !(pathSeparator(line[last], true) && !slashInWords(line, last))) last--;
            if (last > at) out += '*'; // (else only "~", "*" or "/name")
            at = last;
        }
        out += line[at];
    }
    return out;
}

// A log without the folders of the player's files. Each folder the game knows (`folders`: the discs', the packs',
// the save folder...) is "*", and any other path is "*" up to its last name: "/mnt/Games/PS1/Disc 1.cue" is
// "*/Disc 1.cue". The log itself has "~" for the home folder (`home`), so a folder in there is looked for in that form too.
inline std::string shortenedLog(const std::string& log, const std::vector<std::string>& folders, std::string home,
                                bool windows = WINDOWS_PATHS) {
    while (!home.empty() && pathSeparator(home.back(), windows)) home.pop_back();
    std::vector<std::string> forms;
    for (std::string folder : folders) {
        while (!folder.empty() && pathSeparator(folder.back(), windows)) folder.pop_back();
        // "/", "C:", "." or a bare name is too little to look for
        if (std::none_of(folder.begin(), folder.end(), [&](char c) { return pathSeparator(c, windows); })) continue;
        forms.push_back(folder);
        if (!home.empty() && folder.size() > home.size() && folderAt(folder, 0, home, windows)) {
            forms.push_back("~" + folder.substr(home.size()));
        }
    }
    // the longest first: a folder goes before the one that it is in
    std::stable_sort(forms.begin(), forms.end(),
                     [](const std::string& a, const std::string& b) { return a.size() > b.size(); });

    std::string known; // the log with those as "*"
    for (size_t at = 0; at < log.size();) {
        size_t length = 0;
        for (const std::string& form : forms) {
            if (at > 0 && nameCharacter(log[at - 1])) break; // in the middle of a name
            if (length == 0 && folderAt(log, at, form, windows)) length = form.size();
        }
        known += length > 0 ? '*' : log[at];
        at += std::max<size_t>(length, 1);
    }

    std::string out;
    for (size_t from = 0, to; from < known.size(); from = to + 1) {
        to = std::min(known.find('\n', from), known.size());
        out += shortenedLine(known.substr(from, to - from));
        if (to < known.size()) out += '\n';
    }
    return out;
}

} // namespace menu

#endif
