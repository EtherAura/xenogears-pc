#ifndef PC_PWBATTLE_H
#define PC_PWBATTLE_H

/*
 * Perfect Works Build's battle rules as the port's own C (PLATFORM_PC; include/pc_perfectworks.h, docs/pwb/
 * battle-statuses.md and battle-attacks-gears.md). The battle overlay's C tests a feature where PW changes it
 * (`if (pcPerfectWorks(PW_X))`) and calls these for the rule:
 *
 *   port/src/game/battle/pwb_rules.c   the rules as arithmetic on their inputs (no game state; unit-tested,
 *                                      port/src/game/battle/test/pwbrulestest.c)
 *   port/src/game/battle/pwb_battle.c  the rules on the battle's state: effects, defence, Divvy Up, the Booster,
 *                                      the Deus flag, the attack-ring tables
 *
 * Where PW's program does not do what PW's documents say, the rule plays as PW ships it unless the Perfect Works
 * fixes setting is on (pcPerfectWorksFixes; the `fixes` arguments below).
 */

#include <common.h> /* <>: the including engine's own (engine/include forwards here) */

/* ---- pwb_rules.c ---- */

/* The status timer slot (m15C_statusTimers) of status word `type` and its bits `mask` (Var8_2Sub1), 0xF none. */
int pwbStatusSlot(int type, int mask, int fixes);
/* The battle message of a status PW's table names differently from the release's, or -1 (the release's). */
int pwbStatusMessage(int type, int mask, int fixes);
/* A defence scaled by (4 + 2 up - 2 down) / 4: Def UP / Def Down, Eth Def UP / Eth Def Down. */
u16 pwbQuarterScale(u16 value, int up, int down);
/* The target's D+/D- statuses on foot (m88 | m8A): 4 +1/5, 0x200 +1/10, 8 -1/5, 0x100 -1/10. */
u16 pwbFootDefenceMods(u16 defence, u16 bits);
/* A Gear's A+/A- (attacker gear.m80: 8 +1/5, 2 +1/10, 4 -1/5, 0x10 -1/10) and D+/D- (target gear.m80: 4 +1/5,
 * 1 +1/10, 8 -1/5, 0x20 -1/10). */
u16 pwbGearAttackMods(u16 attack, u16 bits);
u16 pwbGearDefenceMods(u16 defence, u16 bits);
/* The damage before the formula's power scaling: *attackTerm - *defenceTerm (on foot: 4A - A/4 + P - 3D, the
 * fixes' Ether rows 5A - A/4 + P - 4D; a Gear: 4A - A/8 + P - 3D, Ether rows 5 and 4). */
void pwbFootTerms(u16 attack, u16 defence, s32 power, int ether, int fixes, s32* attackTerm, s32* defenceTerm);
void pwbGearTerms(u16 attack, u16 defence, s32 power, int ether, s32* attackTerm, s32* defenceTerm);
/* A Deathblow's attack value (formula 2): about product / 20 + extra / 8, as a halfword. */
u16 pwbDeathblowValue(u32 product, u32 extra);
/* A Gear's Ether amp: halved under ETH Down, at least 4 (x1). */
u8 pwbGearEtherAmp(u8 amp, int etherDown);
/* A turn's Booster fuel after the generators (gear.m82: 4 none, 1 three quarters, 2 half). */
u32 pwbFuelSaver(u32 fuel, u16 accessories);
/* attackMul's weak point for a single attack element: the opposite element's block bits (0xF00), and with the
 * fixes Bart's Weak to bits (0xF0); 3 or 0. */
int pwbWeakPoint(int elements, u32 bits);

/* ---- pwb_battle.c ---- */

void pwbEffectDispatch(void);
void pwbStatusOnHit(int self);
u16 pwbFootDefence(u16 defence);
u16 pwbDefUpMask(void);
u16 pwbEtherDefence(u16 ether);
u16 pwbGearTargetBase(u16 base);
void pwbWitherWeaken(u16* attack, u16* defence);
void pwbPierce(u16* defence, s32* power);
s32 pwbResistDefence(u8 elements, u8 targetIsGear);
void pwbDivvyUpFlag(u8 entity);
void pwbDivvyUpReset(u8 entity);
void pwbBillyAmmoElement(void);
void pwbDriveBonus(u8 entity);
s32 pwbBoosterFuel(u8 entity, s32* fuel);
void pwbBoosterToggle(u8 entity);
s32 pwbAtbHasted(s32 entity);
s32 pwbBoosterLook(s32 entity);
void pwbDeusFlagSet(const u8* script);
s32 pwbDeusSkip(void);
void pwbDeusClear(void);
void pwbRingLayouts(void);
/* The battle's sprite table (0C/03's first member, battleFont) as it loads: a mod's pictures for its Japanese buttons
 * put back as the release has them, since the port exchanges them itself for the buttons in use (pwb_battle.c). */
void pwbBattleSprites(u8* font);

#endif /* PC_PWBATTLE_H */
