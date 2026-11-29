/*
 * Save states from the gamepad (statepad.h): Select+R1 saves to the selected
 * slot, Select+L1 loads it.
 *
 * Threads: the game thread only (pad.c's vblank). Host state: the setting
 * and the player's hands, never in a save state.
 */

#include "statepad.h"

#include <stddef.h>

#include "savestate.h"
#include "settings.h"

#define PAD_L1 0x0004u
#define PAD_R1 0x0008u
#define PAD_SELECT 0x0100u
#define PAD_START 0x0800u

static int on, onValid;
static unsigned onRevision;

int stateButtonsOn(void) {
    if (!onValid || onRevision != settingsRevision()) {
        on = settingsInt("state_buttons", 0) != 0;
        onRevision = settingsRevision();
        onValid = 1;
    }
    return on;
}

void stateButtonsSet(int value) {
    settingsDescribe("state_buttons", "state_buttons: 1 for save states from the gamepad (Select+R1 saves to the "
                                      "selected slot, Select+L1 loads it); 0 off (default)");
    settingsSetInt("state_buttons", value != 0);
    settingsSave();
    onValid = 0;
}

/* Held together with one of the two going down this vblank (not inside the
 * game's soft reset, Start+Select+L1+R1; not with both shoulders). */
static int chordDown(unsigned chord, unsigned buttons, unsigned down) {
    return (buttons & chord) == chord && (down & chord) && !(buttons & PAD_START) &&
           (buttons & (PAD_L1 | PAD_R1)) != (PAD_L1 | PAD_R1);
}

static unsigned lastButtons;
void statePad(unsigned buttons) {
    unsigned down = buttons & ~lastButtons;
    lastButtons = buttons;
    if (!stateButtonsOn() || stateRequestSave == NULL || stateRequestLoad == NULL || stateSelectedSlot == NULL) {
        return;
    }
    if (chordDown(PAD_SELECT | PAD_R1, buttons, down)) {
        stateRequestSave(stateSelectedSlot());
    } else if (chordDown(PAD_SELECT | PAD_L1, buttons, down)) {
        stateRequestLoad(stateSelectedSlot());
    }
}

int statePadHoldsSelect(void) {
    return stateButtonsOn() && stateRequestSave != NULL && stateAvailable(NULL);
}
