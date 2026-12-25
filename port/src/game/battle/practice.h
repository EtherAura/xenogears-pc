#ifndef PORT_GAME_BATTLE_PRACTICE_H
#define PORT_GAME_BATTLE_PRACTICE_H

#include "battle/battle.h"

int pcPracticeStill(int entity);
int pcPracticeSilenceEnemies(void); /* once after loadEnemies, returns 1 in practice */
/* The loader's response flags for an enemy slot (3..10), before practice cleared them. */
const sUnkMonsterStatus* pcPracticeScripts(int entity);

#endif
