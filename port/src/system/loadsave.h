#ifndef PORT_SYSTEM_LOADSAVE_H
#define PORT_SYSTEM_LOADSAVE_H

#include "card/saves.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Check the current block and give a single reason for refusal, or NULL on
 * success. A request checks again and owns its copy until the next boot. */
int loadSaveCan(const CardGameSave* save, const char** why);
int loadSaveRequest(const CardGameSave* save);

/* Read XG_LOAD_SAVE once before the first boot. Only an immediate start
 * returns 1. A timed request waits for the game's VBlank point. */
int loadSaveEnv(void);
void loadSaveVBlank(uint32_t vblank);

/* options.c: only the reset that prepares the disc can use the block.
 * The mode stays available for both kernel reads, even once taken. */
int loadSavePending(void);
void loadSavePrepare(void);
int loadSaveBootMode(void);
int loadSaveStartState(void);
void loadSaveCancel(void);

#ifdef __cplusplus
}
#endif
#endif
