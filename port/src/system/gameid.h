#ifndef PORT_SYSTEM_GAMEID_H
#define PORT_SYSTEM_GAMEID_H

/* The running game's identity (include/pc_gameid.h): its id, 0 before its
 * first save; and whether it is a fresh game (the kernel's new game, nothing
 * loaded) rather than a save written before ids existed. */
#ifdef __cplusplus
extern "C" {
#endif
unsigned portGameId(void);
int portGameFresh(void);
/* Whether the running game was cleared: set at its end, kept in its saves (the
 * clear record in the free tail) and in save states; a new game is not. */
int portGameCleared(void);
void pcGameIdSetCleared(int cleared);
/* The file of a game's own record: <name>-<id>.txt beside settings.ini, or
 * <name>.txt for id 0 (the saves without one share it). A name with an ending
 * of its own keeps that one: "lastlines.bin" is lastlines-<id>.bin. The caller
 * frees it. NULL without a settings file or memory: nothing on disk. */
char* gameRecordPath(const char* name, unsigned id);
/* A record keeper's hook (weak, the extras' bestiary): the game changed
 * (a new game, a loaded save, a save state), or the running game was just
 * given its id (assigned 1): its records move under that id. Weak for the
 * callers only, as include/pc_bestiary.h's are (PC_BESTIARY_DEFINE: the file
 * that defines it). */
#ifdef PC_BESTIARY_DEFINE
void pcBestiaryGameChanged(unsigned id, int fresh, int assigned);
#else
void pcBestiaryGameChanged(unsigned id, int fresh, int assigned) __attribute__((weak));
#endif
#ifdef __cplusplus
}
#endif
#endif
