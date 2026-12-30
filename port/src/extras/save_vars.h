#ifndef PORT_EXTRAS_SAVE_VARS_H
#define PORT_EXTRAS_SAVE_VARS_H

#include "card/saves.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A snapshot of the room variables. NULL selects the paused story. */
int xgSaveVars(const CardGameSave* save, uint16_t vars[512]);
int xgSaveVarsGame(void);
int xgSaveVarsRoom(void); /* the paused story's current field, or -1 */
/* Physical fields reached by this game by the selected save's play time.
 * An older save without a record still identifies the field where it was made. */
void xgSaveVisited(const CardGameSave* save, uint8_t rooms[730]);

/* Game-thread hooks for the optional extras, called by gameid.c and arena.c. */
void xgVisitGame(unsigned id, int assigned, int restoring);
void xgVisitField(void);

#ifdef __cplusplus
}
#endif
#endif
