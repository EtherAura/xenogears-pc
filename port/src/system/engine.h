/*
 * Which engine runs (engine.c; docs/ENGINE_PLAN.md): the Original, the
 * bit-validated game from src/, or the Enhanced, built from the fork in
 * engine/. The setting `engine` (XG_ENGINE for one run) names the one the
 * player wants. The executable that is handed out holds both
 * (port/CMakeLists.txt XG_ENGINE=both) and starts the one asked for. A build
 * of one engine (xenogears, xenogears-enhanced: development and tests) hands
 * over to the other's executable when it is asked for and can be found.
 */
#ifndef XG_ENGINE_H
#define XG_ENGINE_H

#if (defined(__linux__) && !defined(__ANDROID__)) || defined(__FreeBSD__)
#define EXEC_RESTART 1
#else
#define EXEC_RESTART 0
#endif

#ifdef __cplusplus
extern "C" {
#endif

enum { ENGINE_ORIGINAL = 0, ENGINE_ENHANCED = 1 };

int engineThis(void);              /* the engine that is running */
const char* engineName(int e);     /* "original" / "enhanced" (the setting's words) */
const char* engineTitle(int e);    /* "Original" / "Enhanced" */
int engineSetting(void);           /* the setting: ENGINE_*, or -1 when unset */
void engineSetSetting(int e);      /* set it (saved with the settings) */
/* That engine's executable: this one when it holds both engines; else looked
 * for beside this one (and, in a build run from the repository, in the
 * sibling build directories); NULL when none. */
const char* engineExecutable(int e);

/* A folder of packs or other data that lives beside the executable (name:
 * "portrait-packs"): beside this one, or beside the other engine's executable
 * when it is only there (the two engines share one installation). Writes the
 * first existing folder's path, else the one beside this executable, and
 * returns out. */
char* enginePackDir(const char* name, char* out, unsigned long size);

/* main, before it takes its own options off them: the launch arguments as given. Every hand-over
 * passes them on through one carry list:
 *   carried    --extras, --state FILE, --ps1-state FILE, --netplay with its own options (netplay.c netplayArgs), the disc
 *   one-shot   --setup and --menu: acted on by the engine that reads them
 * The start's hand-over (enginePass, engineRedirect: before main has read any of them) passes all of
 * them; a start after a quit (engineStartAfter: engineRestart's, an update's) passes the carried ones,
 * in their order (engineRestartSetup's with --setup before them, and without --netplay's). Android has no
 * command line: the app's arguments come from its intent, which a restart gives the new process again
 * (XgActivity.restartApp). */
void engineInit(int argc, char** argv);

/* main, at the start, once enginePass has stayed: when the setting asks for the other engine and its
 * executable exists, start it in this process's place with the launch arguments (never from a process
 * that was started this way). Returns only when staying with this engine, and says why on stderr when
 * the setting asks for the other one. In an executable with both engines it always stays: enginePass
 * has passed on every start but one with this engine picked on purpose (XG_ENGINE_PICK). */
void engineRedirect(void);

/* An executable with both engines: what an engine's entry returns to the
 * executable's main (port/src/launcher/engines.c) when the setting names the
 * other engine and nothing of the game has started yet; main then calls the
 * other engine's entry with the launch arguments, in the same process.
 * enginePass says whether to (always 0 in a build of one engine); it leaves
 * the settings to the other engine (settingsAbandon). */
#define ENGINE_PASS 0x58474550
int enginePass(void);

/* The settings menu's restart (F1 > System > Engine and updates), and the setup screen's (main.c): engine e saved
 * as the setting, then the game quits as it does from its menu, at the game thread's next safe point
 * (quit.c: a save state being written finishes, the settings and memory cards are written, the GPU,
 * window and audio are released), and engine e starts with the carry list (engineStartAfter). 1 when
 * that quit is asked for. 0 if the restart is unavailable (including a file without execute
 * permission on Linux), with no change to settings or the pending quit. */
int engineRestart(int e);
/* The same into the setup screen, asked for in F1 (System > Discs and BIOS): this program again with --setup and
 * the carry list, as the engine the setting asks for. 0 when it cannot be started again (engineExecutable of the
 * running engine: NULL), and on Android, whose restart takes no options. */
int engineRestartSetup(void);
/* main, once the setup screen or the pre-game menu has saved the starting disc: the disc on the command line leaves
 * the carry list, so a start after this one does not go back to it. */
void engineForgetDisc(void);

/* The end of a quit that starts something (quit.c, once the rest has shut down): an update's
 * executable (update/update_install.c, through quitAndStart) or what engineRestart and its kin chose.
 * On Linux and FreeBSD, this prepares the executable, carry-list arguments and environment (without
 * XG_WAIT_FOR_PID), and an atexit handler registered by engineInit replaces the running process with
 * execve once the rest of the exit handlers finish so the shell or launcher keeps waiting on the same
 * process. On Windows (no in-place exec) and macOS (a process that used the windowing system must not
 * exec), this starts a new process with XG_WAIT_FOR_PID that waits in engineWaitForStarter for this
 * one to end. Android calls androidRestart once the exit handlers have run. 1 when prepared/started. */
int engineStartAfter(const char* exe);
#if EXEC_RESTART
/* Called by quit.c's watchdog when the exit handlers hang after engineStartAfter prepared a restart:
 * on Linux and FreeBSD, replaces the process with execve right away instead of ending it. Returns
 * only when nothing was prepared or execve failed. */
void engineExecNow(void);
#ifdef __linux__
/* Linux: record that main enabled PR_SET_PTRACER_ANY (debug_attach=1), so execve clears it back to
 * default before starting the next run. */
void engineNotePtracer(void);
#endif
#endif
void engineWaitForStarter(void);

/* The other release (the US release's is the Japanese one, and the other way round): each part plays only
 * its own release's discs (the game C is compiled for one), so an executable with both releases
 * (XG_BOTH_RELEASES, port/src/launcher/engines.c) holds both releases' parts. engineOtherRelease: this
 * file, when it holds the other release too, even if it cannot be started again. NULL otherwise
 * (a build of one release, Android). */
const char* engineOtherRelease(void);
/* main, at the start, when the starting disc is the other release's: 1 when this executable holds that
 * release and nothing picked this one on purpose (XG_RELEASE_PICK); main then returns RELEASE_PASS and the
 * launcher starts the other release's entry with the launch arguments (the settings left to it,
 * settingsAbandon). 0 otherwise: this release's setup says the disc is not its own. */
#define RELEASE_PASS 0x58475250
int engineReleasePass(void);
/* Setup chose the other release. Quit as for engineRestart and start this file as that release
 * (XG_RELEASE_PICK) with --setup and any --ps1-state FILE, on setupFolder (XG_SETUP_FOLDER). Carry disc and disc2
 * (empty for no partner) from memory even if the save failed, replacing any XG_DISC and XG_DISC2
 * in the child. 1 when the quit is requested. 0 if this file lacks the other release or the
 * restart is unavailable, with no change to settings or the pending quit. */
int engineRestartRelease(const char* setupFolder);
/* After enginePass and engineRedirect, before reading disc, take the pair into the running part's
 * settings and remove it from the environment so a later choice can replace it. */
void engineTakeReleaseDiscs(void);

#ifdef __cplusplus
}
#endif

#endif
