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

/* main: remember the arguments; then, when the setting asks for the other
 * engine and its executable exists, start it in this process's place with
 * the same arguments (never from a process that was started this way). Returns
 * only when staying with this engine; engineNote says why when the player asked
 * for the other one. */
void engineInit(int argc, char** argv);
void engineRedirect(void);
const char* engineNote(void);

/* An executable with both engines: what an engine's entry returns to the
 * executable's main (port/src/launcher/engines.c) when the setting names the
 * other engine and nothing of the game has started yet; main then calls the
 * other engine's entry with the same arguments, in the same process.
 * enginePass says whether to (always 0 in a build of one engine); it leaves
 * the settings to the other engine (settingsAbandon). */
#define ENGINE_PASS 0x58474550
int enginePass(void);

/* The settings menu: save the settings and start engine e now (this process
 * ends; whatever was not saved in the game is lost). 0 when it cannot. */
int engineRestart(int e);

/* After an update (update/update_install.c, through quit.c quitAndStart):
 * start exe with this run's arguments and do not wait; the caller then ends.
 * The new process (XG_WAIT_FOR_PID) waits for this one to be gone,
 * engineWaitForStarter at the top of main, so the exit handlers' writes (the
 * memory cards, settings.ini) are done before it reads anything. 1 when it
 * started. */
int engineStartAfter(const char* exe);
void engineWaitForStarter(void);

#ifdef __cplusplus
}
#endif

#endif
