/*
 * A desktop run's log file, and what a crash adds to it (crashlog.h).
 *
 * stderr. Linux and FreeBSD: the C library's stderr is replaced by a stream that writes each message to
 * the terminal and to the file at once. The descriptor below it stays as it was: programs the game
 * starts (a file manager) inherit it, and would die on a pipe of ours once the game has quit. What a
 * library writes to the descriptor itself does not reach the file; the one that matters, the C
 * library's word before an abort, is read from where it keeps it. Windows has no such stream: there
 * stderr is a pipe, and a thread writes what comes out of it to both.
 *
 * A crash. A signal handler (Windows: the unhandled exception filter) writes what it can with system
 * calls alone, then what needs the loader and the unwinder, each line at once, so a crash of the crash
 * handler leaves the lines before it. Then the system ends the process as it would have: the same exit
 * status, the same core dump or error report.
 */
#ifndef __ANDROID__

#define _GNU_SOURCE
#include "crashlog.h"

#include <SDL3/SDL.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "env.h"
#include "pc_wide.h"
#include "runlog.h"
#include "symbols.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <signal.h>
#else
#include <dlfcn.h>
#ifdef __ELF__
#include <link.h>
#endif
#include <pthread.h>
#include <signal.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>
#include <unwind.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif
#endif

/* AddressSanitizer reports a crash itself. */
#if defined(__SANITIZE_ADDRESS__)
#define OWN_HANDLERS 0
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define OWN_HANDLERS 0
#endif
#endif
#ifndef OWN_HANDLERS
#define OWN_HANDLERS 1
#endif

/* What the game shows, for a crash's lines (weak: a test links this file alone). */
int pcWideGetMode(void) __attribute__((weak));
int gpuTextureField(void) __attribute__((weak));
uint32_t hwVSyncCount(void) __attribute__((weak));

#define FRAMES 48
#define GIVE_UP_S 10 /* a crash handler that hangs (a lock the crashed thread held) ends the process after this */

static const char crashMark[] = "xenogears: the game crashed: ";
static const char endMark[] = "xenogears: the end of the crash\n";
static const char crashFor[] = ": this run's messages, for a report\n";
static const char notCopied[] = "xenogears: last-crash.log could not be written\n"; /* in the log too: no path */

static struct {
    int on;
    int lastCrashed, noCopy; /* noCopy: last-crash.log does not hold that crash */
    char previous[1024], crash[1024];
    char unfinished[1024 + 64]; /* crash until it is whole */
    char home[1024];
    size_t homeSize, name; /* name: where the folder's own name starts in home */
    char hidden[256];
    size_t hiddenSize, host, hostSize; /* host: where the host alone starts in hidden */
    char about[256];
    uint64_t started;
} run;

/* ---- the file's lines ---- */

static char line[4096];
static size_t lineSize;

static int nameCharacter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' ||
           c == '.' || (c & 0x80) != 0;
}

/* The folder at s (n characters left), not another whose name only starts the same: its length, or 0. */
static size_t folderAt(const char* s, size_t n, const char* folder, size_t size) {
    if (size == 0 || n < size || (n > size && nameCharacter(s[size]))) return 0;
    for (size_t i = 0; i < size; i++) {
        char a = s[i], b = folder[i];
#ifdef _WIN32
        if (a == '/') a = '\\';
        if (b == '/') b = '\\';
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
#endif
        if (a != b) return 0;
    }
    return size;
}

/* What follows a folder of players' folders (written: the text so far): the length of a player's name, or 0.
 * Under Wine the player's folder is another than the one the game's paths go through (Z:/home/<name>). A name may
 * hold spaces and apostrophes: they are of it where a separator ends the whole, without a space right before it.
 * At a path's end such a name cannot be told from the words after it: there it ends at the first of them. */
static size_t playerAt(const char* s, size_t n, const char* written, size_t size) {
    static const char* const folders[] = {"/home/", "/users/"};
    for (size_t i = 0; i < sizeof folders / sizeof folders[0]; i++) {
        size_t k = 0;
        for (; folders[i][k] != '\0' && size >= strlen(folders[i]); k++) {
            char c = written[size - strlen(folders[i]) + k];
            if (c == '\\') c = '/';
            if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
            if (c != folders[i][k]) break;
        }
        if (folders[i][k] != '\0') continue;
        for (k = 0; k < n && nameCharacter(s[k]);) k++;
        if (k == 0) return 0;
        size_t end = k;
        while (end < n && (nameCharacter(s[end]) || s[end] == ' ' || s[end] == '\'')) end++;
        return end < n && (s[end] == '/' || s[end] == '\\') && s[end - 1] != ' ' ? end : k;
    }
    return 0;
}

/* A network address with its port at s, as net.c netAddrText writes one ("1.2.3.4:5", "[1::2]:5"): the
 * address's length, or 0. */
static size_t addressAt(const char* s, size_t n) {
    size_t i = 0;
    if (n > 0 && s[0] == '[') {
        int colons = 0;
        for (i = 1; i < n && s[i] != ']'; i++) {
            char c = s[i];
            if (c == ':') colons++;
            else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F') || c == '.' || c == '%')) return 0;
        }
        i++;
        return colons >= 2 && i + 1 < n && s[i] == ':' && s[i + 1] >= '0' && s[i + 1] <= '9' ? i : 0;
    }
    for (int part = 0; part < 4; part++) {
        size_t first = i;
        while (i < n && i - first < 3 && s[i] >= '0' && s[i] <= '9') i++;
        if (i == first || i >= n || s[i] != (part < 3 ? '.' : ':')) return 0;
        if (part < 3) i++;
    }
    return i + 1 < n && s[i + 1] >= '0' && s[i + 1] <= '9' ? i : 0;
}

/* The hidden text's host alone at in + i (n: all of in), as a word of its own: its length, or 0. */
static size_t hostAt(const char* in, size_t i, size_t n) {
    size_t size = run.hostSize;
    if (size == 0 || n - i < size || memcmp(in + i, run.hidden + run.host, size) != 0) return 0;
    if ((i > 0 && nameCharacter(in[i - 1])) || (n - i > size && nameCharacter(in[i + size]))) return 0;
    return size;
}

/* in as the file keeps it, in out (as long as in at most): the length. hosts: leave out the host alone too. Not
 * in a crash's own lines: they never hold it, and one called "pc" would blank a word of each call ("#00 pc "). */
static size_t forFile(char* out, const char* in, size_t n, int hosts) {
    size_t k = 0;
    char before = ' ';
    for (size_t i = 0; i < n;) {
        size_t skip = folderAt(in + i, n - i, run.home, run.homeSize);
        char instead = '~';
        if (skip == 0 && (before == '/' || before == '\\')) {
            skip = folderAt(in + i, n - i, run.home + run.name, run.homeSize - run.name);
            if (skip == 0) skip = playerAt(in + i, n - i, out, k);
        }
        if (skip == 0) {
            instead = '*';
            if (run.hiddenSize > 0 && n - i >= run.hiddenSize && memcmp(in + i, run.hidden, run.hiddenSize) == 0) {
                skip = run.hiddenSize;
            } else {
                if (hosts) skip = hostAt(in, i, n);
                if (skip == 0 && before != '.' && (before < '0' || before > '9')) skip = addressAt(in + i, n - i);
            }
        }
        before = out[k++] = skip > 0 ? instead : in[i];
        i += skip > 0 ? skip : 1;
    }
    return k;
}

static void endLine(int raw) {
    static char kept[sizeof line + 1];
    size_t n = forFile(kept, line, lineSize, 1);
    lineSize = 0;
    if (raw) {
        kept[n++] = '\n';
        runLogRaw(kept, n);
    } else {
        runLogLine(kept, n);
    }
}

/* Text as stderr gets it, in whole lines to the file. */
static void toFile(const char* text, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (text[i] == '\n' || lineSize == sizeof line) endLine(0);
        if (text[i] != '\n' && text[i] != '\r') line[lineSize++] = text[i];
    }
}

/* ---- the system's part ---- */

#ifdef _WIN32

static HANDLE terminal;  /* where stderr went before, NULL without one */
static HANDLE pipeStart; /* stderr's pipe, for drain's mark; NULL: stderr is not captured */
static HANDLE drained;   /* set as the pump comes to a mark */
static DWORD pumpThread, gameThreadId;
static int capturing;

static uint64_t nowMs(void) {
    return GetTickCount64();
}

static int usable(HANDLE h) {
    return h != NULL && h != INVALID_HANDLE_VALUE && GetFileType(h) != FILE_TYPE_UNKNOWN;
}

static DWORD WINAPI pump(void* from) {
    char text[4096];
    DWORD n, written;
    while (ReadFile(from, text, sizeof text, &n, NULL) && n > 0) {
        for (DWORD at = 0, end; at < n; at = end + 1) {
            for (end = at; end < n && text[end] != '\0';) end++;
            if (end > at) {
                if (terminal != NULL) WriteFile(terminal, text + at, end - at, &written, NULL);
                toFile(text + at, end - at);
            }
            if (end < n) SetEvent(drained); /* a mark: everything before it is written */
        }
    }
    return 0;
}

/* Until the pump has written what is in the pipe, at most half a second. A mark goes in after it, a NUL, which
 * no message holds, and the pump says when it is there. (A look at the pipe's other end, PeekNamedPipe, waits
 * for the pump's read there, so until the next message: for ever at the game's end. Wine's does not wait.) */
static void drain(void) {
    DWORD written;
    if (pipeStart == NULL || GetCurrentThreadId() == pumpThread) return;
    ResetEvent(drained);
    if (WriteFile(pipeStart, "", 1, &written, NULL)) WaitForSingleObject(drained, 500);
}

/* SDL writes its messages to the process's own handle, or nowhere: into stderr with the others. */
static void SDLCALL sdlMessage(void* user, int category, SDL_LogPriority priority, const char* message) {
    (void)user;
    (void)category;
    fprintf(stderr, "%s%s\n", priority >= SDL_LOG_PRIORITY_ERROR ? "ERROR: " : priority == SDL_LOG_PRIORITY_WARN ? "WARNING: " : "",
            message);
}

static void captureStart(void) {
    HANDLE out, in, mark, old = GetStdHandle(STD_ERROR_HANDLE);
    if (drained == NULL && (drained = CreateEventA(NULL, TRUE, FALSE, NULL)) == NULL) return;
    if (!CreatePipe(&out, &in, NULL, 1 << 16)) return;
    /* a handle of its own to where stderr went, for the pump: the old one closes with stderr's descriptor */
    if (!usable(old) || !DuplicateHandle(GetCurrentProcess(), old, GetCurrentProcess(), &terminal, 0, TRUE,
                                         DUPLICATE_SAME_ACCESS)) {
        terminal = NULL;
    }
    /* the pump first: a pipe that nobody empties would stop the game at its next message */
    HANDLE thread = CreateThread(NULL, 0, pump, out, 0, &pumpThread);
    if (thread == NULL) {
        CloseHandle(in);
        CloseHandle(out);
        return;
    }
    CloseHandle(thread);
    /* (without one of its own, drain does nothing: a message at the end may be lost) */
    if (!DuplicateHandle(GetCurrentProcess(), in, GetCurrentProcess(), &mark, 0, FALSE, DUPLICATE_SAME_ACCESS)) mark = NULL;
    int fd = _open_osfhandle((intptr_t)in, _O_BINARY);
    /* a program without a console has no descriptor under stderr */
    int ready = fd >= 0 && (_fileno(stderr) >= 0 || freopen("NUL", "w", stderr) != NULL) && _dup2(fd, _fileno(stderr)) == 0;
    if (fd >= 0) _close(fd);
    else CloseHandle(in);
    if (!ready) { /* the pipe's last end closes: the pump ends */
        if (mark != NULL) CloseHandle(mark);
        return;
    }
    /* the process's own handle, which the programs the game starts inherit: not the pipe, which ends with the game */
    SetStdHandle(STD_ERROR_HANDLE, terminal);
    setvbuf(stderr, NULL, _IONBF, 0);
    pipeStart = mark;
    capturing = 1;
    SDL_SetLogOutputFunction(sdlMessage, NULL);
    atexit(drain); /* the first one registered runs last */
}

/* The pipe stays until the next capture's takes its place under stderr, which ends the pump. */
static void captureStop(void) {
    drain();
    if (pipeStart != NULL) CloseHandle(pipeStart);
    pipeStart = NULL;
}

/* A crash's text, past the pipe. */
static void toTerminal(const char* text, size_t n) {
    DWORD written;
    HANDLE h = capturing ? terminal : GetStdHandle(STD_ERROR_HANDLE);
    if (usable(h)) WriteFile(h, text, (DWORD)n, &written, NULL);
}

#else

static FILE* terminalStream; /* the C library's own stderr */

static uint64_t nowMs(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

static void toTerminal(const char* text, size_t n) {
    while (n > 0) {
        ssize_t k = write(2, text, n);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return; /* closed */
        text += k;
        n -= (size_t)k;
    }
}

#if defined(__GLIBC__) || defined(__FreeBSD__) /* elsewhere (musl) stderr cannot be replaced */
static ssize_t message(void* cookie, const char* text, size_t n) {
    int saved = errno;
    (void)cookie;
    toTerminal(text, n);
    toFile(text, n);
    errno = saved;
    return (ssize_t)n;
}

static void captureStart(void) {
    cookie_io_functions_t f = {0};
    f.write = message;
    FILE* both = fopencookie(NULL, "w", f);
    if (both == NULL) return;
    setvbuf(both, NULL, _IONBF, 0);
    fflush(stderr);
    terminalStream = stderr;
    stderr = both;
}

static void captureStop(void) {
    if (terminalStream == NULL) return;
    FILE* both = stderr;
    stderr = terminalStream;
    terminalStream = NULL;
    fclose(both);
}
#else
static void captureStart(void) {}
static void captureStop(void) {}
#endif

#endif

/* ---- a crash's lines ---- */

/* One line at a time, made without stdio. */
static char crashLine[1024];
static size_t crashSize;

static void add(const char* s) {
    while (*s != '\0' && crashSize + 1 < sizeof crashLine) crashLine[crashSize++] = *s++;
}

static void addHex(uint64_t v, int digits) {
    char s[17];
    int n = 0;
    for (; v != 0 || n < digits || n == 0; v >>= 4) s[n++] = "0123456789abcdef"[v & 15];
    while (n > 0 && crashSize + 1 < sizeof crashLine) crashLine[crashSize++] = s[--n];
}

static void addNumber(uint64_t v) {
    char s[21];
    int n = 0;
    for (; v != 0 || n == 0; v /= 10) s[n++] = (char)('0' + v % 10);
    while (n > 0 && crashSize + 1 < sizeof crashLine) crashLine[crashSize++] = s[--n];
}

static void crashOut(void) {
    static char kept[sizeof crashLine];
    crashLine[crashSize++] = '\n';
    toTerminal(crashLine, crashSize);
    runLogRaw(kept, forFile(kept, crashLine, crashSize, 0));
    crashSize = 0;
}

/* Everything known without the loader: what (after crashMark), what runs, what it shows. */
static void crashStart(void) {
    static const char* const modes[PC_WIDE_KINDS] = {
        [PC_WIDE_KERNEL] = "start",       [PC_WIDE_FIELD] = "field",       [PC_WIDE_BATTLE] = "battle",
        [PC_WIDE_WORLDMAP] = "world map", [PC_WIDE_BATTLING] = "battling", [PC_WIDE_MENU] = "menu",
        [PC_WIDE_MOVIE] = "movie",
    };
    if (lineSize > 0) endLine(1); /* a message without its end */
    crashOut();
    add("    ");
    add(run.about);
    crashOut();
    int mode = pcWideGetMode != NULL ? pcWideGetMode() : -1;
    add("    showing: ");
    add(mode >= 0 && mode < PC_WIDE_KINDS ? modes[mode] : "unknown");
    if (gpuTextureField != NULL) {
        int field = gpuTextureField();
        add(", field ");
        if (field < 0) add("none");
        else addNumber((uint64_t)field);
    }
    if (hwVSyncCount != NULL) {
        add(", vblank ");
        addNumber(hwVSyncCount());
    }
    add(", ");
    addNumber((nowMs() - run.started) / 1000);
    add(" s after the start");
    crashOut();
}

static void crashEnd(void) {
    toTerminal(endMark, sizeof endMark - 1);
    if (!runLogIsOpen()) return;
    runLogRaw(endMark, sizeof endMark - 1);
    if (!runLogCopy(run.crash, run.unfinished)) {
        toTerminal(notCopied, sizeof notCopied - 1);
        runLogRaw(notCopied, sizeof notCopied - 1);
        return;
    }
    toTerminal(run.crash, strlen(run.crash));
    toTerminal(crashFor, sizeof crashFor - 1);
}

/* One call, as Android's tombstones write it, so that one tool names both: its number, its address in
 * its file, the file, its function where a name is known, the file's build ID. */
static void frame(int i, uint64_t address, const char* file, const char* name, const char* buildId) {
    add("    #");
    if (i < 10) add("0");
    addNumber((uint64_t)i);
    add(" pc ");
    addHex(address, 16);
    add("  ");
    add(file);
    if (name[0] != '\0') {
        add(" (");
        add(name);
        add(")");
    }
    if (buildId[0] != '\0') {
        add(" (BuildId: ");
        add(buildId);
        add(")");
    }
    crashOut();
}

static const char* baseName(const char* path) {
    const char* base = path;
    for (; *path != '\0'; path++) {
        if (*path == '/' || *path == '\\') base = path + 1;
    }
    return base;
}

#ifdef _WIN32

/* The call at pc: its module and its address there (the file's own is its preferred base plus this). */
static void moduleFrame(int i, uint64_t pc) {
    HMODULE module = NULL;
    char path[1024] = "";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)(uintptr_t)pc, &module)) {
        GetModuleFileNameA(module, path, sizeof path);
    }
    frame(i, module != NULL ? pc - (uint64_t)(uintptr_t)module : pc, module != NULL ? baseName(path) : "(no module)", "", "");
}

static int readable(uint64_t address) {
    MEMORY_BASIC_INFORMATION m;
    return VirtualQuery((void*)(uintptr_t)address, &m, sizeof m) != 0 && m.State == MEM_COMMIT &&
           (m.Protect & (PAGE_NOACCESS | PAGE_GUARD)) == 0;
}

static void calls(CONTEXT c) {
    for (int i = 0; i < FRAMES && (i == 0 || c.Rip != 0); i++) {
        moduleFrame(i, c.Rip - (i > 0)); /* a caller's is where it goes on: the call is before it */
        DWORD64 base = 0, frameAt = 0;
        void* data = NULL;
        PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(c.Rip, &base, NULL);
        if (f != NULL) {
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &data, &frameAt, NULL);
        } else { /* a function that calls none, or a jump to nowhere: who called is on top of the stack */
            if (!readable(c.Rsp)) break;
            c.Rip = *(const DWORD64*)(uintptr_t)c.Rsp;
            c.Rsp += 8;
        }
    }
}

static void addThread(void) {
    add(GetCurrentThreadId() == gameThreadId ? ", on the game's thread" : ", on another thread");
}

/* 1 for the first crash, which is written. Another thread's meanwhile waits for the end of the process; one
 * of the handler itself is the system's at once. */
static int first(void) {
    static volatile LONG by;
    LONG me = (LONG)GetCurrentThreadId(), was = InterlockedCompareExchange(&by, me, 0);
    if (was != 0 && was != me) Sleep(GIVE_UP_S * 1000);
    return was == 0;
}

#define HEAP_CORRUPTION 0xC0000374u /* ntstatus.h's STATUS_HEAP_CORRUPTION */

static LONG WINAPI onException(EXCEPTION_POINTERS* e) {
    const EXCEPTION_RECORD* r = e->ExceptionRecord;
    static const struct {
        DWORD code;
        const char* name;
    } names[] = {
        {EXCEPTION_ACCESS_VIOLATION, "access violation"},      {EXCEPTION_IN_PAGE_ERROR, "a page could not be read"},
        {EXCEPTION_ILLEGAL_INSTRUCTION, "illegal instruction"}, {EXCEPTION_PRIV_INSTRUCTION, "privileged instruction"},
        {EXCEPTION_INT_DIVIDE_BY_ZERO, "division by zero"},    {EXCEPTION_STACK_OVERFLOW, "stack overflow"},
        {EXCEPTION_DATATYPE_MISALIGNMENT, "misaligned access"}, {EXCEPTION_BREAKPOINT, "breakpoint"},
        {HEAP_CORRUPTION, "heap corruption"},
    };
    if (!first()) return EXCEPTION_CONTINUE_SEARCH;
    drain();
    add(crashMark);
    add("exception 0x");
    addHex(r->ExceptionCode, 8);
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        if (names[i].code == r->ExceptionCode) {
            add(" (");
            add(names[i].name);
            add(")");
        }
    }
    if ((r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION || r->ExceptionCode == EXCEPTION_IN_PAGE_ERROR) &&
        r->NumberParameters >= 2) {
        add(r->ExceptionInformation[0] == 1 ? " writing 0x" : r->ExceptionInformation[0] == 8 ? " running 0x" : " reading 0x");
        addHex(r->ExceptionInformation[1], 1);
    }
    addThread();
    crashStart();
    calls(*e->ContextRecord);
    crashEnd();
    return EXCEPTION_CONTINUE_SEARCH; /* on to the system's own report */
}

/* The heap found damaged goes to the system's report past the filter: seen on its way there. (Every other
 * exception comes by here too, those that a driver handles itself as well: the filter's.) */
static LONG WINAPI onAnyException(EXCEPTION_POINTERS* e) {
    return e->ExceptionRecord->ExceptionCode == HEAP_CORRUPTION ? onException(e) : EXCEPTION_CONTINUE_SEARCH;
}

static void onAbort(int sig) {
    CONTEXT c;
    (void)sig;
    if (!first()) return;
    drain();
    add(crashMark);
    add("abort");
    addThread();
    crashStart();
    RtlCaptureContext(&c);
    calls(c);
    crashEnd();
}

static void* anyException;

static void handlersStart(void) {
    ULONG room = 64 << 10; /* for the filter, after a stack overflow */
    gameThreadId = GetCurrentThreadId();
    SetThreadStackGuarantee(&room);
    SetUnhandledExceptionFilter(onException);
    anyException = AddVectoredExceptionHandler(0, onAnyException);
    signal(SIGABRT, onAbort);
}

static void handlersStop(void) {
    if (anyException != NULL) RemoveVectoredExceptionHandler(anyException);
    SetUnhandledExceptionFilter(NULL);
    signal(SIGABRT, SIG_DFL);
}

#else

static const int crashSignals[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT};
static const char* const crashNames[] = {"SIGSEGV (a bad memory access)", "SIGBUS (a bad memory access)",
                                         "SIGILL (an illegal instruction)", "SIGFPE (a bad calculation)", "SIGABRT (abort)"};
enum { CRASH_SIGNALS = sizeof crashSignals / sizeof crashSignals[0] };

static pthread_t gameThread;
#ifdef __GLIBC__
/* What the C library said before it aborted ("free(): invalid pointer", a failed assertion): kept for
 * debuggers, written past stderr's stream. */
static struct AbortMessage {
    unsigned size;
    char text[];
}** abortMessage;
#endif

/* The registers the signal interrupted: the instruction, the stack pointer. */
#if defined(__linux__) && defined(__x86_64__)
#define PC(u) (u)->uc_mcontext.gregs[REG_RIP]
#define SP(u) (u)->uc_mcontext.gregs[REG_RSP]
#elif defined(__FreeBSD__) && defined(__x86_64__)
#define PC(u) (u)->uc_mcontext.mc_rip
#define SP(u) (u)->uc_mcontext.mc_rsp
#elif defined(__linux__) && defined(__aarch64__)
#define PC(u) (u)->uc_mcontext.pc
#define CALLER(u) (u)->uc_mcontext.regs[30]
#endif

typedef struct {
    uintptr_t at[FRAMES];
    int count;
    uintptr_t from; /* where they start: the handler's own come first */
    int passed;     /* the handler's own passed so far; -1: at `from`, or after it */
    int returned;   /* `from` is where a call returns to */
} Calls;

static _Unwind_Reason_Code nextCall(struct _Unwind_Context* context, void* arg) {
    Calls* c = arg;
    int exact = 0;
    uintptr_t ip = (uintptr_t)_Unwind_GetIPInfo(context, &exact);
    if (c->passed >= 0) {
        if (ip != c->from) return ++c->passed < 16 ? _URC_NO_REASON : _URC_END_OF_STACK;
        c->passed = -1;
        exact = !c->returned;
    }
    if (ip == 0) return _URC_END_OF_STACK;
    c->at[c->count++] = exact ? ip : ip - 1; /* the call is before where it returns to */
    return c->count < FRAMES ? _URC_NO_REASON : _URC_END_OF_STACK;
}

/* The calls that led to the crash, the innermost first. */
static void calls(Calls* c, ucontext_t* u) {
#ifdef PC
    Dl_info info;
    uintptr_t pc = (uintptr_t)PC(u);
    c->from = pc;
    _Unwind_Backtrace(nextCall, c);
    if (c->count > 1 || dladdr((void*)pc, &info) != 0) return;
    /* A call of a function that is not there (a NULL one): nothing says how to unwind from such an address,
     * but all the call has done is leave its return address. Unwound as if it had returned; then the
     * registers are the crash's again. */
#ifdef SP
    uintptr_t sp = (uintptr_t)SP(u);
    c->from = *(const uintptr_t*)sp;
    SP(u) += 8;
#else
    c->from = (uintptr_t)CALLER(u);
#endif
    PC(u) = c->from;
    c->at[0] = pc;
    c->count = c->returned = 1;
    c->passed = 0;
    _Unwind_Backtrace(nextCall, c);
    PC(u) = pc;
#ifdef SP
    SP(u) = sp;
#endif
#else
    (void)u;
    c->passed = -1;
    _Unwind_Backtrace(nextCall, c);
#endif
}

/* The program or library loaded at base (its file's header comes first): what the system added to the
 * file's addresses, and in id, if there is one, the build ID that its linker wrote. */
static uintptr_t loadedAt(const void* base, char* id, size_t size) {
#ifdef __ELF__
    const ElfW(Ehdr)* eh = base;
    const ElfW(Phdr)* ph = (const void*)((const char*)base + eh->e_phoff);
    uintptr_t bias = eh->e_type == ET_EXEC ? 0 : (uintptr_t)base;
    id[0] = '\0';
    for (int i = 0; i < eh->e_phnum; i++) {
        if (ph[i].p_type != PT_NOTE) continue;
        const char* notes = (const char*)(bias + ph[i].p_vaddr);
        for (size_t at = 0; at + sizeof(ElfW(Nhdr)) <= ph[i].p_memsz;) {
            const ElfW(Nhdr)* n = (const void*)(notes + at);
            size_t name = at + sizeof *n, value = name + (((size_t)n->n_namesz + 3) & ~(size_t)3);
            at = value + (((size_t)n->n_descsz + 3) & ~(size_t)3);
            if (at > ph[i].p_memsz) break;
            if (n->n_type != NT_GNU_BUILD_ID || n->n_namesz != 4 || memcmp(notes + name, "GNU", 4) != 0) continue;
            size_t k = 0;
            for (size_t b = 0; b < n->n_descsz && k + 2 < size; b++) {
                id[k++] = "0123456789abcdef"[(unsigned char)notes[value + b] >> 4];
                id[k++] = "0123456789abcdef"[notes[value + b] & 15];
            }
            id[k] = '\0';
            return bias;
        }
    }
    return bias;
#else
    if (size > 0) id[0] = '\0';
    return (uintptr_t)base;
#endif
}

static void moduleFrame(int i, uintptr_t pc) {
    Dl_info info;
    char name[200], id[72];
    if (dladdr((void*)pc, &info) == 0 || info.dli_fname == NULL) {
        frame(i, pc, "(no module)", "", "");
        return;
    }
    uintptr_t address = pc - loadedAt(info.dli_fbase, id, sizeof id);
    const char* function = symbolName((void*)pc, name, sizeof name) ? name : info.dli_sname;
    frame(i, address, baseName(info.dli_fname), function != NULL ? function : "", id);
}

static void onCrash(int sig, siginfo_t* info, void* context) {
    static volatile int busy;
    if (__sync_lock_test_and_set(&busy, 1)) {
        for (;;) pause(); /* another thread's crash is being written; the process ends after it */
    }
    struct sigaction plain = {0};
    plain.sa_handler = SIG_DFL;
    sigemptyset(&plain.sa_mask);
    sigaction(SIGALRM, &plain, NULL);
    sigset_t wake;
    sigemptyset(&wake);
    sigaddset(&wake, SIGALRM);
    pthread_sigmask(SIG_UNBLOCK, &wake, NULL);
    alarm(GIVE_UP_S);

    add(crashMark);
    for (int i = 0; i < CRASH_SIGNALS; i++) {
        if (crashSignals[i] == sig) add(crashNames[i]);
    }
    if (info->si_code > 0 && (sig == SIGSEGV || sig == SIGBUS)) {
        int known = 1;
#ifdef SI_KERNEL /* x86's kernel gives none for one that no address can be: a pointer overwritten */
        known = info->si_code != SI_KERNEL;
#endif
        add(known ? " at address 0x" : " at an impossible address");
        if (known) addHex((uintptr_t)info->si_addr, 1);
    } else if (info->si_code <= 0 && sig != SIGABRT) {
        add(" sent by a program");
    }
    if (pthread_equal(pthread_self(), gameThread)) {
        add(", on the game's thread");
    } else {
        char name[17] = "";
#ifdef __linux__
        prctl(PR_GET_NAME, name, 0, 0, 0);
#endif
        add(", on another thread ");
        add(name);
    }
    crashStart();
#ifdef __GLIBC__
    if (sig == SIGABRT && abortMessage != NULL && *abortMessage != NULL) {
        const char* said = (*abortMessage)->text;
        add("    the C library: ");
        for (; *said != '\0' && *said != '\n' && crashSize + 1 < sizeof crashLine; said++) crashLine[crashSize++] = *said;
        crashOut();
    }
#endif

    static Calls c;
    calls(&c, context);
    for (int i = 0; i < c.count; i++) moduleFrame(i, c.at[i]);
    crashEnd();

    /* The system's own end: a fault comes again when this returns; a signal sent is sent again. */
    sigaction(sig, &plain, NULL);
    if (info->si_code <= 0) raise(sig);
}

static _Unwind_Reason_Code noCall(struct _Unwind_Context* context, void* arg) {
    (void)context;
    (void)arg;
    return _URC_END_OF_STACK;
}

static void handlersStart(void) {
    static unsigned char stack[64 << 10]; /* for a crash of the stack itself */
    stack_t alternate = {0};
    alternate.ss_sp = stack;
    alternate.ss_size = sizeof stack;
    sigaltstack(&alternate, NULL);

    /* What the handler needs, found now rather than in a crash: the unwinder, the loader's tables, the
     * executable's file. */
    Dl_info info;
    gameThread = pthread_self();
    _Unwind_Backtrace(noCall, NULL);
    char name[200];
    if (dladdr((void*)(uintptr_t)handlersStart, &info) != 0) symbolName((void*)(uintptr_t)handlersStart, name, sizeof name);
#ifdef __GLIBC__
    abortMessage = dlvsym(RTLD_DEFAULT, "__abort_msg", "GLIBC_PRIVATE");
#endif

    struct sigaction sa = {0};
    sa.sa_sigaction = onCrash;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    for (int i = 0; i < CRASH_SIGNALS; i++) sigaddset(&sa.sa_mask, crashSignals[i]);
    for (int i = 0; i < CRASH_SIGNALS; i++) sigaction(crashSignals[i], &sa, NULL);
}

static void handlersStop(void) {
    for (int i = 0; i < CRASH_SIGNALS; i++) signal(crashSignals[i], SIG_DFL);
}

#endif

/* ---- the run ---- */

static long processId(void) {
#ifdef _WIN32
    return (long)GetCurrentProcessId();
#else
    return (long)getpid();
#endif
}

/* The run before ended in a crash: its lines are at the end of its file. A handler that did not come to
 * its last line, or could not write last-crash.log, made none: it is made here. (SDL_CopyFile may leave
 * anything at its target when it fails: a second name first, here too.) */
static void lookBack(void) {
    static char tail[64 << 10];
    FILE* f = fopen(run.previous, "rb");
    if (f == NULL) return;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, size > (long)sizeof tail - 1 ? size - ((long)sizeof tail - 1) : 0, SEEK_SET);
    size_t n = fread(tail, 1, sizeof tail - 1, f);
    fclose(f);
    for (size_t i = 0; i < n; i++) {
        if (tail[i] == '\0') tail[i] = ' ';
    }
    tail[n] = '\0';
    const char* crash = strstr(tail, crashMark);
    if (crash == NULL) return;
    run.lastCrashed = 1;
    const char* end = strstr(crash, endMark);
    if (end != NULL && strstr(end, notCopied) == NULL) return;
    run.noCopy = !SDL_CopyFile(run.previous, run.unfinished) || !SDL_RenamePath(run.unfinished, run.crash);
    if (run.noCopy) SDL_RemovePath(run.unfinished);
}

static int filePath(char* path, size_t size, const char* folder, const char* name, const char* part) {
    int n = snprintf(path, size, "%s/%s%s%s.log", folder, name, part[0] != '\0' ? "-" : "", part);
    return n > 0 && (size_t)n < size;
}

/* "": none. */
static void passVariable(const char* value) {
#ifdef _WIN32
    _putenv_s("XG_RUN_LOG_PASS", value);
#else
    if (value[0] != '\0') setenv("XG_RUN_LOG_PASS", value, 1);
    else unsetenv("XG_RUN_LOG_PASS");
#endif
}

void crashLogStart(const char* folder, const char* part, const char* about) {
    if (run.on) return;
    run.on = 1;
    run.started = nowMs();
    snprintf(run.about, sizeof run.about, "%s", about);
    const char* home = SDL_GetUserFolder(SDL_FOLDER_HOME);
    size_t n = home != NULL ? strlen(home) : 0;
    while (n > 0 && (home[n - 1] == '/' || home[n - 1] == '\\')) n--;
    if (n > 1 && n < sizeof run.home) {
        memcpy(run.home, home, n);
        run.homeSize = n;
        for (size_t i = 0; i < n; i++) {
            if (home[i] == '/' || home[i] == '\\') run.name = i + 1;
        }
    }
    if (folder != NULL && filePath(run.previous, sizeof run.previous, folder, "previous-run", part) &&
        filePath(run.crash, sizeof run.crash, folder, "last-crash", "")) {
        /* each part's own: two that crash at once do not write in one file */
        snprintf(run.unfinished, sizeof run.unfinished, "%s%s%s.tmp", run.crash, part[0] != '\0' ? "-" : "", part);
        if (envInt("XG_RUN_LOG_PASS", -1) == processId()) {
            passVariable("");
            runLogResume(folder, part);
        } else {
            runLogOpen(folder, part);
        }
        lookBack();
        if (runLogIsOpen()) captureStart();
    }
    if (OWN_HANDLERS) handlersStart();
    fprintf(stderr, "xenogears: %s\n", about);
    if (run.lastCrashed) {
        fprintf(stderr, "xenogears: the run before this one crashed: %s\n", run.noCopy ? run.previous : run.crash);
    }
}

void crashLogPass(void) {
    if (!run.on) return;
    char pid[32];
    snprintf(pid, sizeof pid, "%ld", processId());
    passVariable(pid);
    if (OWN_HANDLERS) handlersStop();
    captureStop();
    runLogClose();
    run.on = 0;
}

void crashLogHide(const char* text) {
    size_t n = strlen(text);
    if (n > sizeof run.hidden) n = sizeof run.hidden;
    memcpy(run.hidden, text, n);
    run.hiddenSize = n;
    /* the host, as net.c netResolveHostPort takes it: "host:port", one colon, or "[ipv6]:port" */
    const char* all = run.hidden;
    size_t from = n > 0 && all[0] == '[', end = from;
    while (end < n && all[end] != (from > 0 ? ']' : ':')) end++;
    int port = from > 0 ? end + 1 < n && all[end + 1] == ':' : end < n && memchr(all + end + 1, ':', n - end - 1) == NULL;
    run.host = from;
    run.hostSize = port ? end - from : 0;
}

int crashLogLastCrashed(void) {
    return run.lastCrashed;
}

int crashLogCopied(void) {
    return run.lastCrashed && !run.noCopy;
}

void crashLogSay(const char* text) {
#ifdef _WIN32
    if (_fileno(stderr) >= 0) (void)!_write(_fileno(stderr), text, (unsigned)strlen(text));
    drain();
#else
    toTerminal(text, strlen(text));
    if (lineSize > 0) endLine(1);
    runLogRaw(text, strlen(text));
#endif
}

#endif /* !__ANDROID__ */
