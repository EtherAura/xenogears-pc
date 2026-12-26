#ifndef PORT_SYSTEM_CRASHLOG_H
#define PORT_SYSTEM_CRASHLOG_H

/*
 * What a desktop run leaves for a report (xg-ev49y). The game's messages go to stderr, which a player
 * rarely sees: a start from an icon or a menu shows none, and a crash only closes the window. So a
 * player's run writes them to a file as well, and a crash adds what crashed:
 *
 *   last-run.log       this run's messages, as they come (runlog.h: at 1 MB, its start and its end)
 *   previous-run.log   the run before's
 *   last-crash.log     the copy for a report, shared by the main process and netplay. A start that
 *                      recovers a missing copy leaves a newer file in place
 *
 * beside settings.ini. A report is public, so in the files the player's home folder reads "~", as does
 * any other folder of its name (/run/media/<name>) and every folder in /home or Users, and network
 * addresses are left out; the terminal shows every message as before.
 *
 * A crash's lines name the signal or exception, what the game was showing, and the calls that led
 * there, as addresses in the executable and the libraries. A development build names its functions; a
 * release's executable holds no names, and tools/crash_symbols.py names them from what its build kept.
 *
 * Runs without a player (XG_HEADLESS, XG_SETTINGS=none) write no file and leave a crash to the
 * system: tests and tools read stderr and the exit status. XG_RUN_LOG=1 asks for both there too (with
 * XG_SETTINGS=none for a crash's lines alone: there is no folder for a file), and XG_RUN_LOG=0 turns
 * them off. Android has its own (port/android/loader/xgloader.c, CrashReport.java): its files leave the
 * same addresses out (logaddress.h), and crashLogHide is the one call here that does something there.
 */

#ifdef __ANDROID__

static inline void crashLogStart(const char* folder, const char* part, const char* about) {
    (void)folder;
    (void)part;
    (void)about;
}
static inline void crashLogPass(void) {}
static inline int crashLogLastCrashed(void) { return 0; }
static inline int crashLogCopied(void) { return 0; }
static inline const char* crashLogFile(void) { return ""; }

#else

/* Both, from here to the end of the process. folder: where the files go (NULL: none, a crash's lines
 * go to stderr alone); part: "" for the game's main process, else what this one is beside it
 * ("netplay"), in its files' names; about: what runs, in one line, for a crash's. Called on the thread
 * that runs the game. */
void crashLogStart(const char* folder, const char* part, const char* about);

/* This half of the executable hands over to the other release's (main.c, RELEASE_PASS): its
 * crashLogStart writes on in the same file. */
void crashLogPass(void);

/* Whether this part's previous run crashed. */
int crashLogLastCrashed(void);

/* Whether last-crash.log held that crash at the start. If the copy failed or belongs to the other
 * process, this part's previous-run.log or previous-run-netplay.log has the crash. */
int crashLogCopied(void);

/* The file that holds the newest crash, if any run left one: last-crash.log, or previous-run.log for a crash that
 * could not be copied. "" without a folder. */
const char* crashLogFile(void);

/* A message from where stdio is no use (a signal handler, the quit watchdog's last word): on stderr
 * and in the file by the time this returns. */
void crashLogSay(const char* text);

#endif

/* The files leave this text out from now on, in place of the call's before: the address the player typed
 * to join a match, host:port or [ipv6]:port as typed. The host alone is left out too, as a word of its
 * own. On Android too: there it goes to the loader, which writes the files, in the messages' own pipe. */
void crashLogHide(const char* text);

#endif /* PORT_SYSTEM_CRASHLOG_H */
