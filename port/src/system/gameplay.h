#ifndef PORT_GAMEPLAY_H
#define PORT_GAMEPLAY_H

#include "pc_gameplay.h" /* PC_CHEAT_* */

int pcGameplayEncounterRate(void);
void pcGameplaySetEncounterRate(int percent);

enum GameplayEnemyStat {
    GAMEPLAY_ENEMY_HP, GAMEPLAY_ENEMY_ATTACK, GAMEPLAY_ENEMY_ETHER,
    GAMEPLAY_ENEMY_DEFENCE, GAMEPLAY_ENEMY_ETHER_DEFENCE, GAMEPLAY_ENEMY_AGILITY,
    GAMEPLAY_ENEMY_STAT_COUNT
};
int pcGameplayHardMode(void);
void pcGameplaySetHardMode(int hard);
int pcGameplayEnemyMultiplier(int stat);
void pcGameplaySetEnemyMultiplier(int stat, int percent);
const char* pcGameplayEnemyKey(int stat);

/* EXP and gold for random battles (the original keys) and for scripted ones. */
enum GameplayReward {
    GAMEPLAY_REWARD_EXP, GAMEPLAY_REWARD_GOLD, GAMEPLAY_REWARD_SCRIPTED_EXP, GAMEPLAY_REWARD_SCRIPTED_GOLD,
    GAMEPLAY_REWARD_COUNT
};
int pcGameplayRewardMultiplier(int reward);
void pcGameplaySetRewardMultiplier(int reward, int percent);
const char* pcGameplayRewardKey(int reward);

/* The class of the battle that started last (pc_gameplay.h records it). */
enum GameplayBattleClass { GAMEPLAY_BATTLE_SCRIPTED, GAMEPLAY_BATTLE_RANDOM };
int pcGameplayBattleClass(void);
void pcGameplaySetBattleClass(int cls); /* tests */
/* reset.c: forget a roll or retry that never reached battleMain. */
void pcGameplayBattleReset(void);

/* Cheats (pc_gameplay.h PC_CHEAT_*): the stored setting (one-hit kills:
 * GAMEPLAY_ONE_HIT_*), its key, and the setter. */
#define GAMEPLAY_ONE_HIT_OFF 0
#define GAMEPLAY_ONE_HIT_RANDOM 1
#define GAMEPLAY_ONE_HIT_ALL 2
int pcGameplayCheatSetting(int cheat);
void pcGameplaySetCheat(int cheat, int value);
const char* pcGameplayCheatKey(int cheat);

/* Deathblow practice per eligible attack, 0..1000 percent (100: original). */
int pcGameplayDeathblowLearning(void);
void pcGameplaySetDeathblowLearning(int percent);

/* Retry a battle lost to the native game over from its start
 * (port/src/game/main/retry.c, port/src/game/battle/retryprompt.c). */
int pcGameplayBattleRetry(void);
void pcGameplaySetBattleRetry(int enabled);
void pcGameplayBattleRetryClass(void);

/* The enemy info window in battle (port/src/game/battle/enemyinfo.c), and
 * its rule to show an enemy's HP only once the party has beaten that enemy
 * type before (the extras' bestiary record). */
#define GAMEPLAY_ENEMY_INFO_OFF 0
#define GAMEPLAY_ENEMY_INFO_ALWAYS 1
#define GAMEPLAY_ENEMY_INFO_BEATEN 2
int pcGameplayEnemyInfoMode(void);
void pcGameplaySetEnemyInfoMode(int mode);
int pcGameplayEnemyInfo(void);      /* the window at all (mode != off) */
int pcGameplayEnemyInfoKnown(void); /* HP only once beaten (mode beaten) */
/* The menu keeps the player's choice even when pcGameplayTurnOrder is off online. */
enum GameplayTurnOrderMode {
    GAMEPLAY_TURN_ORDER_OFF, GAMEPLAY_TURN_ORDER_SELECT, GAMEPLAY_TURN_ORDER_ALWAYS
};
int pcGameplayTurnOrderMode(void);
void pcGameplaySetTurnOrder(int mode);
int pcGameplayTurnOrderCount(void);
void pcGameplaySetTurnOrderCount(int count);
/* Only a lone Select's release toggles the window. *chord remembers
 * other buttons pressed with it until release. */
int pcGameplaySelectTap(int previous, int held, int* chord);

/* Dialogue: text_speed (1 original, 2..8, 0 instant), holding confirm for
 * instant text, auto-advance after 1..10 seconds (0 off). */
int pcGameplayTextSpeed(void);
void pcGameplaySetTextSpeed(int speed);
int pcGameplayTextHold(void);
void pcGameplaySetTextHold(int enabled);
int pcGameplayTextAutoAdvance(void);
void pcGameplaySetTextAutoAdvance(int seconds);
void pcGameplaySetChestMessages(int enabled);
int pcGameplayTimedText(const unsigned char* text, int twoByteLead);

int pcGameplayOriginalBugFixes(void);
void pcGameplaySetOriginalBugFixes(int enabled);
int pcGameplayDeusCameraFix(void);
void pcGameplaySetDeusCameraFix(int enabled);
/* Uninterrupted combos (default off; port/src/game/battle/combo.c). */
int pcGameplayUninterruptedCombos(void);
void pcGameplaySetUninterruptedCombos(int enabled);
/* Disable battle flashes (default off; b_800B6F0C.c, b_800B15D8.c). */
int pcGameplayDisableBattleFlashes(void);
void pcGameplaySetDisableBattleFlashes(int enabled);
/* Auto-run (default off; port/src/game/field/autorun.c): the stored setting,
 * and what the game goes by (off in an online session). */
int pcGameplayAutoRunSetting(void);
int pcGameplayAutoRun(void);
void pcGameplaySetAutoRun(int enabled);
/* Comfort buttons (default off). pc_gameplay.h has the getter. */
void pcGameplaySetMenuComfort(int enabled);
/* Random battle music: 0 the game's (default), 1 the area's song goes on. pc_gameplay.h has the
 * effective choice, 0 online. */
int pcGameplayBattleMusicSetting(void);
void pcGameplaySetBattleMusic(int choice);
/* Deathblow hints (default off). pc_gameplay.h has the effective choice, 0 while learning is at 0%. */
int pcGameplayDeathblowCoachSetting(void);
void pcGameplaySetDeathblowCoach(int enabled);
/* Page through equipment (default off, always off online). */
int pcGameplayEquipPagesSetting(void);
int pcGameplayEquipPages(void);
void pcGameplaySetEquipPages(int enabled);
/* Party Change on foot, stored preference and effective offline setting. */
int pcGameplayPartyChangeAnywhereSetting(void);
int pcGameplayPartyChangeAnywhere(void);
void pcGameplaySetPartyChangeAnywhere(int enabled);
/* The Enhanced engine's 60 Hz field (default on there; the Original never asks). */
int pcGameplayField60(void);
void pcGameplaySetField60(int on);
/* The Enhanced engine's 60 Hz 20/15 fps rooms (field60slow; default on there,
 * always off in the Original), and the stored setting in either engine. */
int pcGameplayField60Slow(void);
int pcGameplayField60SlowSetting(void);
/* The Enhanced engine's 60 Hz world map (default on there; the Original never asks). */
int pcGameplayWorldmap60(void);
void pcGameplaySetWorldmap60(int on);
/* The Enhanced engine's 60 Hz battle (default on there; always off in the Original). */
int pcGameplayBattle60(void);
void pcGameplaySetBattle60(int on);

#endif
