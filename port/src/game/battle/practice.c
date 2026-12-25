/* Practice uses a versus formation. Enemies pass their turns and neither
 * respond to a hit nor run a script at the end of the player's turn. */
#include "common.h"
#include "main/battle.h"
#include "pc_arena.h"
#include "practice.h"
#include "versus.h"

static sUnkMonsterStatus original[8];
static int enemyTurnResolved;

int pcPracticeStill(int entity) {
    return entity >= 3 && entity < 11 && pcArenaPractice();
}

/* battleTickMain skips the script and attack when the turn is already resolved. */
void pcVersusMonsterTurn(u8 entity, s32 status) {
    if (pcPracticeStill(entity)) {
        enemyTurnResolved = 1;
        return;
    }
    enemyTurnResolved = pcVersusChooseMonsterTurn(entity, status);
}

int pcVersusEnemyTurnResolved(void) { return enemyTurnResolved; }

int pcPracticeSilenceEnemies(void) {
    int i;
    if (!pcArenaPractice()) return 0;
    for (i = 0; i < 8; i++) {
        sUnkMonsterStatus* enemy = &unknownMonsterStatus0[i];
        original[i] = *enemy;
        enemy->m0_hasWhenAttackedScript = 0;
        enemy->m1_hasEndOfTurnScript = 0;
    }
    return 1;
}

const sUnkMonsterStatus* pcPracticeScripts(int entity) {
    return pcPracticeStill(entity) ? &original[entity - 3] : NULL;
}
