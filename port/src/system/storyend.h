#ifndef PORT_SYSTEM_STORYEND_H
#define PORT_SYSTEM_STORYEND_H

#include "main/game_state.h"

typedef struct {
    GameState game;
    s16 battleVars[16]; /* the part of battleScriptGameStateVars a card save keeps */
} StoryCopy;

/* Game thread. At the top of a field frame, fill the returned copy before
 * the game can park. NULL on every frame except entry to the last bosses. */
StoryCopy* storyEndRoom(int disc, int room);
void storyEndMovie(int disc, int room, int movie);
int storyEndReached(void);

#endif
