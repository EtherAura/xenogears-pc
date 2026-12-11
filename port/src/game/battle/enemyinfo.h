/*
 * The Select enemy-info window's rule for who is listed (enemyinfo.c,
 * pcBattleEnemyInfo), apart from the drawing so a test can call it
 * (port/src/system/test/enemyinfotest.c, gameplay_enemyinfotest).
 */
#ifndef PC_ENEMYINFO_H
#define PC_ENEMYINFO_H

#include "common.h"
#include "battle/battle.h"

#define PC_ENEMY_INFO_FIRST_ENEMY 3 /* entities 3..10 are enemies */
#define PC_ENEMY_INFO_KO 0x8000     /* m7C_statusFlags[0]: knocked out */

/* An entity's current and maximum HP as the window shows them: a Gear's
 * (m15A_flags 0x80) are its gear HP, never below 0. */
static inline void pcEnemyInfoHp(const sBattleEntity* e, u32* hp, u32* maxHp) {
    if (e->m15A_flags & 0x80) {
        *hp = e->mA4_gear.m60_hp < 0 ? 0 : (u32)e->mA4_gear.m60_hp;
        *maxHp = (u32)e->mA4_gear.m64_maxHp;
    } else {
        *hp = e->m0_base.m4C_HP;
        *maxHp = e->m0_base.m4E_MaxHP;
    }
}

/* Defeated: the knock-out bit the battle's damage step sets when HP reaches
 * 0 (on m0_base for a character and a Gear alike, and on the gear's own word
 * for a Gear) and tests to pass a downed entity by (b_80085350.c; the enemy
 * scripts' ifEntityKO, b_80079674.c, reads the same bit), or HP 0 as the
 * window reads it. */
static inline s32 pcEnemyInfoDefeated(const sBattleEntity* e) {
    u32 hp;
    u32 maxHp;

    if (e->m0_base.m7C_statusFlags[0] & PC_ENEMY_INFO_KO) {
        return 1;
    }
    if ((e->m15A_flags & 0x80) && (e->mA4_gear.m7C_statusFlags & PC_ENEMY_INFO_KO)) {
        return 1;
    }
    pcEnemyInfoHp(e, &hp, &maxHp);
    return hp == 0;
}

/* Whether the window lists the entity in slot: on the side listed (side, a
 * bit per slot), its slot filled, not hidden (hidden: the visual entity's
 * m3_hidden), an enemy the game would name (monsterFlags 0x400 clear), not
 * defeated, and the one marked target when there is one (only >= 0). */
static inline s32 pcEnemyInfoListed(const sBattleEntity* e, s32 slot, u16 side, u8 filled, u8 hidden, s32 only) {
    if (!(side & (1 << slot)) || !filled || (hidden & 0x80)) {
        return 0;
    }
    if (slot >= PC_ENEMY_INFO_FIRST_ENEMY && (e->m0_base.m34_monsterFlags & 0x400)) {
        return 0;
    }
    if (only >= 0 && slot != only) {
        return 0;
    }
    return !pcEnemyInfoDefeated(e);
}

#endif
