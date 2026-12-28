/* Called before the frame's safe point, with the room's scripts set up. */
#include "../../system/storyend.h"

extern s32 fieldMapNumber;
extern s16 battleScriptGameStateVars[20];
s32 getCurrentDiscNumber(void);
void saveStateToKernel(void);

void pcFieldStoryCopy(void) {
    StoryCopy* copy = storyEndRoom(getCurrentDiscNumber(), fieldMapNumber & 0xFFF);
    if (!copy) return;

    saveStateToKernel();
    copy->game = gameState;
    __builtin_memcpy(copy->battleVars, battleScriptGameStateVars, sizeof copy->battleVars);
    /* A card load takes its entrance from variable 42. There is no save
     * point here to set it, so use this entry's variable 1 in the copy. */
    copy->game.m1930_fieldVarsBackup[42] = copy->game.m1930_fieldVarsBackup[1];
}
