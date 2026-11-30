/*
 * Auto-run (F1 > Controls > Auto-run, auto_run; xg-hdtr).
 *
 * On the field the player's character, on foot or in a Gear, walks, and runs
 * while the run button is held: updateEntityEventCode3 (f_8008083C.c) picks
 * animation 2 over animation 1, whose step is the longer one, when the
 * script pad word has bit 0x40, the game's Cancel button. The same reading
 * sets a jump's speed in the air, so a jump made running goes twice as far.
 * With the setting on that one reading is the other way round: the character
 * runs unless the button is held, and walks while it is.
 *
 * Only where the game listens to the button. A room's script can take
 * buttons out of the pad words (OP_D5's mask, inputAllowedMask2: six rooms
 * of the Goliath Factory, fields 260 to 268, take 0x40 out with FFBF on
 * their own conditions and give it back with FFFF), and a field's first
 * frames blank every pad word (g_updateAllEntitiesSub2Var0). The character
 * walks then on the PS1 whatever is held, so it walks here too.
 *
 * The pad words themselves are left as they are: scripts that test the
 * button (opcodes 0x31, 0x32, 0xE2), dialogue and the pause read it as
 * before. The world map has no run. Off: the original.
 */
#include "common.h"
#include "field/field.h"
#include "pc_gameplay.h"

extern u16 inputAllowedMask;
extern u16 inputAllowedMask2;
extern s32 g_updateAllEntitiesSub2Var0;

#define RUN_BUTTON 0x40

/* updateEntityEventCode3, for the player's character: 1 when it runs this
 * frame as far as the button goes (the caller keeps its other conditions). */
int pcFieldRunHeld(void) {
    int held = (padButtonForScripts & RUN_BUTTON) != 0;

    if (!pcGameplayAutoRun()) {
        return held;
    }
    if (!(inputAllowedMask & inputAllowedMask2 & RUN_BUTTON) || g_updateAllEntitiesSub2Var0 != 0) {
        return 0;
    }
    return !held;
}
