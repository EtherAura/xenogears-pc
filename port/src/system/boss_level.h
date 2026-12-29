#ifndef PORT_BOSS_LEVEL_H
#define PORT_BOSS_LEVEL_H

/*
 * Boss gauntlet, "Bosses: Follow the party's level" (gauntlet_bosses=level):
 * a boss is as hard for the party as it was for the story's party that met
 * it, or for a stronger one where that party cannot win (pcGauntletBossFits).
 * Off by default; then nothing here changes a number.
 *
 * Only the boss's own numbers change, on the difficulty's path (gameplay.c):
 * its battle script goes on in the disc's numbers, so the HP it waits for and
 * what it sets keep their meaning. The party's level comes first, the
 * difficulty multiplies what that gives, the field's limit is last.
 *
 * Two parties are compared by the battle's own formulas (src/battle/
 * b_800941A4.c). `then`: the fight's heroes as the story has them where it
 * meets the boss. `now`: a save's party as it is; ready-made heroes at their
 * level, but with the story's equipment, so that better equipment still helps.
 *   - The boss's defences go with the heroes' attack and ether.
 *   - Its HP go with what a turn of the heroes then takes off it, by hits or by ether.
 *   - Its attack and ether take the same share of a hero's HP, on average.
 *   - Its hit and evade keep the chances; its agility stays.
 * A number too large for its field stays at the field's limit: that boss is
 * easier than it should be, except that its HP make up for a full defence.
 */

#include "battle/battle.h"
#include "card/heroes.h"
#include "savestate.h"

/* A member in this fight, on foot or in the Gear. */
typedef struct {
    int hp;
    int plain, blow;      /* the attack behind a plain hit, and behind the deathblow at the end of a turn */
    int chip;             /* the power of the hits before it, 20 for one of full strength */
    int ether;            /* four times the ether; in a Gear, as often as its amp */
    int guard;            /* defence or armor */
    int etherGuard;       /* ether defence, */
    int gearEtherGuard;   /* and what the Gear adds against another Gear's ether */
    int hit, evade;
} PcBossFighter;

typedef struct {
    int count;            /* members of each; 0: the bosses are as in the story */
    PcBossFighter then[XG_PARTY_MEMBERS], now[XG_PARTY_MEMBERS];
} PcBossMatch;

/* The rows of the disc's attack tables that a fighter's turn needs: on foot the hits and deathblows of each character,
 * in Gears the first deathblows. */
enum { PC_BOSS_FOOT_ROWS = 20, PC_BOSS_GEAR_ROWS = 6 };
typedef struct {
    sBattle800CDD40Sub foot[11][PC_BOSS_FOOT_ROWS];
    sBattle800CDD40Sub gear[XG_HERO_GEARS][PC_BOSS_GEAR_ROWS];
} PcBossAttacks;

/* gear NULL: on foot. 0 for a record of no character. */
int pcBossFighter(PcBossFighter* out, const GameStateCharacter* c, const GameStateSize20* moves,
                  const GameStateGear* gear, const PcBossAttacks* attacks);
/* A Gear of these parts (XgPartyRecord m3B8_gearEquip), as the game rebuilds it. 0 for a part that is none. */
int pcBossGear(GameStateGear* out, const XgHeroTables* t, int gear, const uint8_t parts[XG_PARTY_GEAR_EQUIP]);

/* gameplay.c, as a battle starts (boss_level_game.c): the match of this fight, or none. */
void pcBossLevelBattle(void);
void pcBossLevelSet(const PcBossMatch* match); /* NULL: none */
/* An enemy as the loader copied it into its slot (3-10): what the level makes of it. Its output, hit, evade and second
 * defence, which the difficulty leaves alone, change here. */
void pcBossLevelLoaded(void* entity, int slot);
void pcBossLevelCopied(int dest, int source);
int pcBossLevelOn(int slot);
/* One of its numbers at the party's level, not held to the field's limit. stat: GAMEPLAY_ENEMY_*; gear: a Gear's
 * multiplier, armor or ether armor. The number itself where the level does not count. */
int pcBossLevelValue(int slot, int stat, int gear, int value);
/* The script reads (1) or writes (0) its output, hit or evade: 1, and *value translated; else 0. */
int pcBossLevelScript(int slot, int field, int* value, int read);

#endif
