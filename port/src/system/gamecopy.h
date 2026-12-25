#ifndef PORT_SYSTEM_GAMECOPY_H
#define PORT_SYSTEM_GAMECOPY_H

#ifdef __cplusplus
extern "C" {
#endif

/* Whether process number `process` runs now and is another copy of the game: its executable has this one's file
 * name. A number alone says little, since the system gives it to another program later (soon after a restart of the
 * machine). 0 for this process itself, for one that has ended, and where the system does not say (Android, where
 * the app has one process and the system says how it ended). */
int gameCopyRuns(long process);

#ifdef __cplusplus
}
#endif

#endif
