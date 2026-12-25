// The performance log's file (ui/perflog.h, xg-i6kna), as diagnostics.cpp writes it: made-up rows, in a folder of the
// test's own. What a process's exit leaves and what a full disk does are runs of this program itself (--child).

#include "ui/perflog.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#ifndef _WIN32
#include <signal.h>
#include <sys/resource.h>
#endif

static int checks, failures;
#include "test/check.h"

using menu::PerfLog;
using menu::PerfLogRow;
using menu::PerfLogStart;

namespace {

const char* const stamp = "0000-00-00-000000";
const char* const fileName = "perf-0000-00-00-000000.log";
const char* const secondName = "perf-0000-00-00-000000-2.log";
const char* const thirdName = "perf-0000-00-00-000000-3.log";

static_assert(CPU_KINDS == 13, "the rows' text below has 13 timed parts");
const PerfLogStart start = {stamp, "a day, a time", "test", "v0", "none",
                            {"a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m"}};

const PerfLogRow rows[3] = {
    {{100, 1000, 8.5, 4.25, 2, 0.5, 0.25, {1.5}, {0, 0}, 0, 0, 0}, false, 0, 30, 40, 12, "field"},
    {{101, 2000, 10, 5, 3, 0.25, 1.5, {3, 0, 0.75}, {0, 0}, 0, 0, 1}, true, 3.25, 20.5, 40, 12, "battle"},
    {{102, 1500, 8.5, 4.25, 4, 0.75, 20, {1.5}, {0, 0}, 2, 1, 0}, true, 4.75, 24.5, 42.5, -1, "?"},
};

const char* const header =
    "# Xenogears performance log, a day, a time: the test engine, v0; settings none\n"
    "# A line per vblank. Times in ms since the vblank before (XG_CPU_TIMING's line, port/src/system/cputime.c):\n"
    "# wall, cpu (the game thread's), game (cpu less the timed parts), the timed parts (each exclusive),\n"
    "# runq (waiting for a core), idle, late (the vblank's delivery after its due time); gpu: the GPU time of\n"
    "# the passes whose results came back (about a vblank late; '-' without timestamps); queue, target: the\n"
    "# audio output's queue and target in ms; dry, cut, starved: audio events since the vblank before; field:\n"
    "# the game's field id; mode: what the game shows. The summary follows the last line.\n"
    "vb wall cpu game a b c d e f g h i j k l m runq idle late gpu queue target dry cut starved field mode\n";

const char* const rowText[3] = {
    "100 1000.000 8.500 4.250 1.500 0.000 0.000 0.000 0.000 0.000 0.000 0.000 0.000 0.000 0.000 0.000 0.000 "
    "0.500 2.000 0.250 - 30.0 40.0 0 0 0 12 field\n",
    "101 2000.000 10.000 5.000 3.000 0.000 0.750 0.000 0.000 0.000 0.000 0.000 0.000 0.000 0.000 0.000 0.000 "
    "0.250 3.000 1.500 3.250 20.5 40.0 0 0 1 12 battle\n",
    "102 1500.000 8.500 4.250 1.500 0.000 0.000 0.000 0.000 0.000 0.000 0.000 0.000 0.000 0.000 0.000 0.000 "
    "0.750 4.000 20.000 4.750 24.5 42.5 2 1 0 -1 ?\n",
};

// The whole file of a log of the three rows, its summary beginning with `first`.
std::string wholeLog(const char* first) {
    std::string text = header;
    for (const char* row : rowText) text += row;
    return text + "# summary: " + first + "\n"
        "# summary: mean/worst ms: wall 1500.000/2000.000 cpu 9.000/10.000 game 4.500/5.000 gpu 4.000/4.750 "
        "idle 3.000/4.000 runq 0.500/0.750\n"
        "# summary: parts: a 2.000/3.000 c 0.250/0.750\n"
        "# summary: slowest vblank 101 (wall 2000.000 ms); late vblanks: 2 by more than 1 ms, 1 by more than a frame "
        "(worst 20.000 ms at vblank 102)\n"
        "# summary: audio: 1 underruns, 2 dry pushes, 1 cuts; queue mean 25.0 ms, least 20.5 ms\n";
}

// Of static storage, as diagnostics.cpp's: destroyed after the exit handler has run.
PerfLog perfLog;

bool writeRows() {
    bool ok = true;
    for (const PerfLogRow& r : rows) ok = perfLog.row(r) && ok;
    return ok;
}

// ---- the runs ----

[[noreturn]] void quit(int code) {
    SDL_Quit();
    exit(code);
}

#ifndef _WIN32
bool limitFiles(rlim_t bytes) {
    struct rlimit limit;
    if (signal(SIGXFSZ, SIG_IGN) == SIG_ERR || getrlimit(RLIMIT_FSIZE, &limit) != 0) return false;
    limit.rlim_cur = bytes;
    return setrlimit(RLIMIT_FSIZE, &limit) == 0;
}

bool unlimitFiles() {
    struct rlimit limit;
    if (getrlimit(RLIMIT_FSIZE, &limit) != 0) return false;
    limit.rlim_cur = limit.rlim_max;
    return setrlimit(RLIMIT_FSIZE, &limit) == 0;
}

// 2000 rows into a file that ends at 20000 bytes; lifted: it could grow again before the close.
int childFull(const char* folder, bool lifted) {
    CHECK(limitFiles(20000));
    CHECK(perfLog.open(folder, start));
    int written = 0, refused = 0;
    for (int i = 0; i < 2000; i++) {
        if (!perfLog.row(rows[i % 3])) refused++;
        else if (refused == 0) written++;
        else failures++; // a log once cut is never whole again
    }
    if (lifted) CHECK(unlimitFiles());
    bool closed = perfLog.close(1);
    CHECK(unlimitFiles());
    EXPECT(written > 0 && refused > 0);
    EXPECT(!closed && !perfLog.isOpen() && perfLog.summary().empty());
    return failures != 0;
}

// The rows wait in the stream's buffer: only the close finds that they cannot be written.
int childFullAtClose(const char* folder) {
    CHECK(limitFiles(strlen(header) + 10));
    CHECK(perfLog.open(folder, start));
    EXPECT(writeRows());
    bool closed = perfLog.close(1);
    CHECK(unlimitFiles());
    EXPECT(!closed && !perfLog.isOpen() && perfLog.summary().empty());
    return failures != 0;
}

// Not even the header fits.
int childFullAtOpen(const char* folder) {
    CHECK(limitFiles(100));
    bool opened = perfLog.open(folder, start);
    CHECK(unlimitFiles());
    EXPECT(!opened && !perfLog.isOpen() && perfLog.name() == fileName);
    return failures != 0;
}
#endif

int child(const std::string& mode, const char* folder) {
    if (mode == "exit") { // the game quits with the log on
        CHECK(SDL_Init(0));
        CHECK(perfLog.open(folder, start) && writeRows());
        quit(0);
    }
    if (mode == "closed") { // the log stopped first
        CHECK(SDL_Init(0));
        CHECK(perfLog.open(folder, start) && writeRows() && perfLog.close(9));
        quit(0);
    }
    if (mode == "closed-then-exit") { // a second log, open at the exit
        CHECK(SDL_Init(0));
        CHECK(perfLog.open(folder, start) && writeRows() && perfLog.close(9));
        CHECK(perfLog.open(folder, start) && writeRows());
        quit(0);
    }
#ifndef _WIN32
    if (mode == "full") return childFull(folder, false);
    if (mode == "full-lifted") return childFull(folder, true);
    if (mode == "full-at-close") return childFullAtClose(folder);
    if (mode == "full-at-open") return childFullAtOpen(folder);
#endif
    return 2;
}

// ---- the checks ----

const char* program;

// The case's own folder, with no log in it; "" when it cannot be made.
std::string caseFolder(const char* name) {
    std::string folder = std::string("ui_perflogtest.scratch/") + name;
    if (!SDL_CreateDirectory(folder.c_str())) return std::string();
    int n = 0;
    char** old = SDL_GlobDirectory(folder.c_str(), "perf-*.log", 0, &n);
    bool ok = old != nullptr;
    for (int i = 0; ok && i < n; i++) ok = SDL_RemovePath((folder + "/" + old[i]).c_str());
    SDL_free(old);
    return ok ? folder : std::string();
}

int logsIn(const std::string& folder) {
    int n = -1;
    SDL_free(SDL_GlobDirectory(folder.c_str(), "perf-*.log", 0, &n));
    return n;
}

// A file's text with "\n" line ends (Windows' text files have "\r\n"), or "(no file)".
std::string textOf(const std::string& folder, const char* name) {
    size_t n = 0;
    char* data = static_cast<char*>(SDL_LoadFile((folder + "/" + name).c_str(), &n));
    if (data == nullptr) return "(no file)";
    std::string text;
    for (size_t i = 0; i < n; i++)
        if (data[i] != '\r') text += data[i];
    SDL_free(data);
    return text;
}

bool same(const std::string& got, const std::string& expected) {
    if (got == expected) return true;
    fprintf(stderr, "ui_perflogtest: got\n%s\nexpected\n%s\n", got.c_str(), expected.c_str());
    return false;
}

// This program in `mode`, to its end: its exit status, -1 when it did not run.
int runChild(const char* mode, const std::string& folder) {
    const char* args[] = {program, "--child", mode, folder.c_str(), nullptr};
    SDL_Process* p = SDL_CreateProcess(args, false);
    int code = -1;
    if (p == nullptr || !SDL_WaitProcess(p, true, &code)) code = -1;
    SDL_DestroyProcess(p);
    return code;
}

int checkExit() {
    std::string folder = caseFolder("exit");
    CHECK(!folder.empty());
    EXPECT(runChild("exit", folder) == 0);
    EXPECT(logsIn(folder) == 1);
    EXPECT(same(textOf(folder, fileName), wholeLog("3 vblanks in 4.5 s (0.67 a second)")));
    return 0;
}

int checkClosed() {
    std::string folder = caseFolder("closed");
    CHECK(!folder.empty());
    EXPECT(runChild("closed", folder) == 0);
    EXPECT(logsIn(folder) == 1);
    EXPECT(same(textOf(folder, fileName), wholeLog("3 vblanks in 9.0 s (0.33 a second)")));

    folder = caseFolder("closed-then-exit");
    CHECK(!folder.empty());
    EXPECT(runChild("closed-then-exit", folder) == 0);
    EXPECT(logsIn(folder) == 2);
    EXPECT(same(textOf(folder, fileName), wholeLog("3 vblanks in 9.0 s (0.33 a second)")));
    EXPECT(same(textOf(folder, secondName), wholeLog("3 vblanks in 4.5 s (0.67 a second)")));
    return 0;
}

int checkFull() {
#ifndef _WIN32
    for (const char* mode : {"full", "full-lifted", "full-at-close", "full-at-open"}) {
        std::string folder = caseFolder(mode);
        CHECK(!folder.empty());
        EXPECTF(runChild(mode, folder) == 0, "%s", mode);
        std::string text = textOf(folder, fileName);
        EXPECTF(text.size() <= 20000 && text.find("# summary: ") == std::string::npos, "%s", mode);
    }
#endif
    return 0;
}

int checkNames() {
    std::string folder = caseFolder("names");
    CHECK(!folder.empty());
    CHECK(perfLog.open(folder, start) && writeRows());
    EXPECT(perfLog.name() == fileName && perfLog.path() == folder + "/" + fileName);
    EXPECT(perfLog.close(9) && perfLog.summary().size() == 5 && perfLog.vblanks() == 3);
    const std::string first = wholeLog("3 vblanks in 9.0 s (0.33 a second)");
    EXPECT(same(textOf(folder, fileName), first));

    CHECK(perfLog.open(folder, start)); // within the same second
    EXPECT(perfLog.name() == secondName && perfLog.path() == folder + "/" + secondName);
    EXPECT(perfLog.summary().empty() && perfLog.vblanks() == 0);
    EXPECT(perfLog.close(0));
    CHECK(perfLog.open(folder, start) && perfLog.name() == thirdName && perfLog.close(0));
    EXPECT(logsIn(folder) == 3);
    EXPECT(same(textOf(folder, fileName), first));
    EXPECT(same(textOf(folder, secondName), std::string(header) + "# summary: 0 vblanks in 0.0 s (0.00 a second)\n"));

    // No such folder: no other name is tried.
    EXPECT(!perfLog.open(folder + "/none", start) && !perfLog.isOpen() && perfLog.name() == fileName);
    EXPECT(perfLog.summary().empty());
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 4 && strcmp(argv[1], "--child") == 0) return child(argv[2], argv[3]);
    program = argv[0];
    int stopped = checkExit() + checkClosed() + checkFull() + checkNames();
    if (stopped != 0 || failures != 0) return 1;
    printf("ui_perflogtest: %d checks passed\n", checks);
    return 0;
}
