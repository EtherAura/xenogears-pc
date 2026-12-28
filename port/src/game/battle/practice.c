/* Practice uses a versus formation. Enemies pass their turns and neither
 * respond to a hit nor run a script at the end of the player's turn. */
#include "common.h"
#include "main/battle.h"
#include "pc_arena.h"
#include "practice.h"
#include "versus.h"

s32 isControllerConnected(s32 port);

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

/* Keep the window height in step with pcArenaPromptBegin. A lone pad
 * normally means player 1 chooses. In practice either pad can choose. */
VersusEnding pcVersusEnding(u8 result) {
    enum { P1_WINS, P2_WINS, ESCAPED, PRACTICE };
#if VERSION_JP
    static const char* const lines[] = {"PLAYER 1", "PLAYER 2", "ESCAPE", "PRACTICE"};
#else
    static const char* const lines[] = {"Player 1 wins", "Player 2 wins", "Player 1 escaped", "Practice is over"};
#endif
    static const char* const logs[] = {"player 1 won", "player 2 won", "player 1 escaped", "practice is over"};
    int outcome = pcArenaPractice() ? PRACTICE : result == 0x81 ? P2_WINS : (result & 0x40) ? ESCAPED : P1_WINS;
    int match = pcArenaMatchOn();
    VersusEnding end = {lines[outcome], logs[outcome], 0, 0};
    if (match) {
        end.solo = match == 1 && (outcome == PRACTICE || pcComSide(0) || pcComSide(1));
        end.players = match == 2 || (!end.solo && isControllerConnected(1)) ? 2 : 1;
    }
    return end;
}
