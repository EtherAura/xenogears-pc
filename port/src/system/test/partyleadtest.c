/* The party places keep their assignment for this run. The battle can change. */
#include <string.h>
#include "pc_arena.h"
#include "pc_gameplay.h"
#include "pc_partylead.h"
#include "system/gameplay.h"
#include "system/pad.h"
#include "test/env.h"

static int checks;
#include "test/check.h"

static int versus, gauntlet, online, preview;
static int battleClass = GAMEPLAY_BATTLE_SCRIPTED;
static int mode = 2, keyboard = 1, gamepad = 1;
int pcVersusSession(void) { return versus; }
int pcGauntletState(void) { return gauntlet; }
int pcGameplayBattleClass(void) { return battleClass; }
int netplayActive(void) { return online; }
int hwInWorld(void) { return preview; }
int portGameMode(void) { return mode; }
int pcArenaPlayer2Keyboard(void) { return keyboard; }
SDL_JoystickID padProfileDevice(int port) { return port == 0 && gamepad ? 7 : 0; }

static int leaders(const char* expected) {
    for (int i = 0; i < 3; i++) {
        if (expected[i] == 'c') {
            CHECK(pcPartyLead(i) == PC_LEAD_COMPUTER);
            continue;
        }
        CHECK(pcPartyLead(i) == (expected[i] == '2' ? PC_LEAD_PLAYER2 : PC_LEAD_YOU));
    }
    CHECK(pcPartyPad2Playing() == (strchr(expected, '2') != NULL));
    CHECK(pcPartyKeyboard2() == (strchr(expected, '2') != NULL));
    return 0;
}

/* The same signs follow the party from battle to battle. Only '2' can take the keyboard. */
static int computer(const char* signs, const char* expected) {
    char random[4], inGauntlet[4] = "yyy";
    memcpy(random, expected, sizeof random);
    for (int i = 0; i < 3 && signs[i]; i++) {
        if (signs[i] == 'c') random[i] = inGauntlet[i] = 'c';
    }
    for (int flag = 0; flag <= 1; flag++) {
        CHECK(!testSetEnv("XG_PARTY_COM_STORY", flag ? "on" : "off"));
        battleClass = GAMEPLAY_BATTLE_RANDOM;
        if (leaders(random)) return 1;
        gauntlet = 1; /* even if the last battle rolled was random */
        if (leaders(flag ? inGauntlet : "yyy")) return 1;
        battleClass = GAMEPLAY_BATTLE_SCRIPTED;
        gauntlet = 2;
        if (leaders(flag ? inGauntlet : "yyy")) return 1;
        gauntlet = 0;
        if (leaders(flag ? random : expected)) return 1;
    }
    battleClass = GAMEPLAY_BATTLE_RANDOM;
    versus = PC_VERSUS_LEAVING;
    if (leaders("yyy")) return 1;
    versus = PC_VERSUS_IN;
    if (leaders("yyy")) return 1;
    versus = PC_VERSUS_IDLE;
    online = 1;
    if (leaders("yyy")) return 1;
    online = 0;
    preview = 1;
    if (leaders("yyy")) return 1;
    preview = 0;
    battleClass = GAMEPLAY_BATTLE_SCRIPTED;
    CHECK(!testSetEnv("XG_PARTY_COM_STORY", "0"));
    return leaders(expected);
}

int main(int argc, char** argv) {
    const char* signs = argc == 3 ? argv[1] : "222";
    const char* expected = argc == 3 ? argv[2] : "222";
    CHECK(argc == 1 || argc == 3);
    CHECK(strlen(expected) == 3);
    CHECK(!testSetEnv("XG_PARTY_LEAD", signs));
    CHECK(!testSetEnv("XG_PARTY_COM_STORY", "0"));
    if (leaders(expected)) return 1;
    CHECK(pcPartyLead(-1) == PC_LEAD_YOU);
    CHECK(pcPartyLead(3) == PC_LEAD_YOU);
    CHECK(pcPartyLead(255) == PC_LEAD_YOU);

    CHECK(!testSetEnv("XG_PARTY_LEAD", expected[0] == '2' ? "yyy" : "222"));
    if (leaders(expected)) return 1;
    mode = 1; /* room */
    CHECK(!pcPartyKeyboard2());
    mode = 3; /* world map */
    CHECK(!pcPartyKeyboard2());
    mode = 2;
    keyboard = 0;
    CHECK(!pcPartyKeyboard2());
    keyboard = 1;
    gamepad = 0;
    CHECK(!pcPartyKeyboard2());
    gamepad = 1;
    if (leaders(expected)) return 1;
    versus = PC_VERSUS_LEAVING;
    if (leaders("yyy")) return 1;
    versus = PC_VERSUS_IN;
    if (leaders("yyy")) return 1;
    versus = PC_VERSUS_IDLE;
    gauntlet = 1;
    if (leaders("yyy")) return 1;
    gauntlet = 2;
    if (leaders("yyy")) return 1;
    gauntlet = 0;
    online = 1;
    if (leaders("yyy")) return 1;
    online = 0;
    preview = 1;
    if (leaders("yyy")) return 1;
    preview = 0;
    if (leaders(expected)) return 1;
    if (computer(signs, expected)) return 1;

    printf("party leaders (%s): %d checks passed\n", signs, checks);
    return 0;
}
