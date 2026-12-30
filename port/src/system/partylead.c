/* The choice of controller follows the party place through changes of members. */
#include "env.h"
#include "gameplay.h"
#include "pad.h"
#include "pc_arena.h"
#include "pc_gameplay.h"
#include "pc_partylead.h"

int netplayActive(void) __attribute__((weak));
int hwInWorld(void) __attribute__((weak));
int pcGameplayBattleClass(void) __attribute__((weak)); /* partyinputtest links without gameplay.c */
int portGameMode(void) __attribute__((weak));
int pcArenaPlayer2Keyboard(void) __attribute__((weak));
SDL_JoystickID padProfileDevice(int port) __attribute__((weak));

static int lead[3];
static int initialized;

int pcPartyLead(int place) {
    if (place < 0 || place >= 3) return PC_LEAD_YOU;
    if (!initialized) {
        const char* text = envText("XG_PARTY_LEAD");
        /* Missing and unknown signs stay with you. */
        for (int i = 0; i < 3 && text && text[i]; i++) {
            lead[i] = text[i] == '2' ? PC_LEAD_PLAYER2 : text[i] == 'c' ? PC_LEAD_COMPUTER : PC_LEAD_YOU;
        }
        initialized = 1;
    }
    if (lead[place] == PC_LEAD_YOU || pcVersusSession() != PC_VERSUS_IDLE ||
        (netplayActive && netplayActive()) || (hwInWorld && hwInWorld())) {
        return PC_LEAD_YOU;
    }
    if (lead[place] == PC_LEAD_COMPUTER) {
        if (!pcGauntletState() && pcGameplayBattleClass && pcGameplayBattleClass() == GAMEPLAY_BATTLE_RANDOM) {
            return PC_LEAD_COMPUTER;
        }
        return envFlag("XG_PARTY_COM_STORY") ? PC_LEAD_COMPUTER : PC_LEAD_YOU;
    }
    return pcGauntletState() ? PC_LEAD_YOU : lead[place];
}

int pcPartyPad2Playing(void) {
    for (int i = 0; i < 3; i++) {
        if (pcPartyLead(i) == PC_LEAD_PLAYER2) return 1;
    }
    return 0;
}

/* Player 1 still needs a controller for Start, dialogue and the results. */
int pcPartyKeyboard2(void) {
    return portGameMode && portGameMode() == 2 && pcPartyPad2Playing() &&
           padProfileDevice && padProfileDevice(0) != 0 && pcArenaPlayer2Keyboard && pcArenaPlayer2Keyboard();
}
