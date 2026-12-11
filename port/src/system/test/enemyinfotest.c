/* The Select enemy-info window's rows (port/src/game/battle/enemyinfo.c,
 * xg-mhvoi): who is listed, by the rule the window itself calls
 * (pcEnemyInfoListed, port/src/game/battle/enemyinfo.h), on battle entities
 * set up in memory. A defeated enemy, a defeated part of a multi-part enemy
 * and a defeated versus opponent leave the list; the living keep their row
 * and their HP; a marked target is listed alone, and not once defeated. */
#include <stdio.h>
#include <string.h>
#include "game/battle/enemyinfo.h"

static int checks;
#include "test/check.h"

#define SLOTS 11
#define ENEMY_SIDE 0x7F8 /* entities 3..10 */
#define PARTY_SIDE 0x7   /* a versus opponent on player 2's screen: 0..2 */

static sBattleEntity entities[SLOTS];
static u8 filled[SLOTS];
static u8 hidden[SLOTS];

static void battle(void) {
    memset(entities, 0, sizeof entities);
    memset(filled, 0, sizeof filled);
    memset(hidden, 0, sizeof hidden);
}

static void character(s32 slot, u16 hp, u16 maxHp) {
    filled[slot] = 1;
    entities[slot].m0_base.m4C_HP = hp;
    entities[slot].m0_base.m4E_MaxHP = maxHp;
}

static void gear(s32 slot, s32 hp, s32 maxHp) {
    filled[slot] = 1;
    entities[slot].m15A_flags = 0x80;
    entities[slot].mA4_gear.m60_hp = hp;
    entities[slot].mA4_gear.m64_maxHp = maxHp;
}

/* As the damage step leaves an entity whose HP reached 0 (b_80085350.c). */
static void knockOut(s32 slot) {
    entities[slot].m0_base.m7C_statusFlags[0] |= PC_ENEMY_INFO_KO;
    if (entities[slot].m15A_flags & 0x80) {
        entities[slot].mA4_gear.m7C_statusFlags |= PC_ENEMY_INFO_KO;
        entities[slot].mA4_gear.m60_hp = 0;
    } else {
        entities[slot].m0_base.m4C_HP = 0;
    }
}

static s32 listed(s32 slot, u16 side, s32 only) {
    return pcEnemyInfoListed(&entities[slot], slot, side, filled[slot], hidden[slot], only);
}

/* The listed slots of side as a bit set. */
static u16 rows(u16 side, s32 only) {
    u16 set = 0;
    for (s32 i = 0; i < SLOTS; i++) {
        if (listed(i, side, only)) set |= 1 << i;
    }
    return set;
}

static int livingEnemy(void) {
    u32 hp;
    u32 maxHp;

    battle();
    character(3, 420, 900);
    CHECK(rows(ENEMY_SIDE, -1) == 1 << 3);
    pcEnemyInfoHp(&entities[3], &hp, &maxHp);
    CHECK(hp == 420 && maxHp == 900);

    /* a living enemy carrying other statuses keeps its row */
    entities[3].m0_base.m7C_statusFlags[0] = 0x1000;
    CHECK(listed(3, ENEMY_SIDE, -1));

    /* a Gear: its gear HP */
    gear(4, 12000, 30000);
    CHECK(rows(ENEMY_SIDE, -1) == ((1 << 3) | (1 << 4)));
    pcEnemyInfoHp(&entities[4], &hp, &maxHp);
    CHECK(hp == 12000 && maxHp == 30000);
    return 0;
}

static int defeatedEnemy(void) {
    battle();
    character(3, 420, 900);
    character(4, 1, 900);

    /* HP 0 alone drops the row */
    entities[3].m0_base.m4C_HP = 0;
    CHECK(!listed(3, ENEMY_SIDE, -1));
    CHECK(listed(4, ENEMY_SIDE, -1));

    /* as the battle leaves it: HP 0 and knocked out */
    knockOut(4);
    CHECK(rows(ENEMY_SIDE, -1) == 0);

    /* the knock-out bit alone drops it too */
    character(5, 300, 900);
    entities[5].m0_base.m7C_statusFlags[0] = PC_ENEMY_INFO_KO;
    CHECK(!listed(5, ENEMY_SIDE, -1));

    /* a Gear at 0 (or below) gear HP, or knocked out */
    gear(6, 0, 30000);
    CHECK(!listed(6, ENEMY_SIDE, -1));
    gear(7, -50, 30000);
    CHECK(!listed(7, ENEMY_SIDE, -1));
    gear(8, 5000, 30000);
    CHECK(listed(8, ENEMY_SIDE, -1));
    knockOut(8);
    CHECK(!listed(8, ENEMY_SIDE, -1));
    return 0;
}

static int multiPart(void) {
    u32 hp;
    u32 maxHp;

    battle();
    character(3, 0, 2000);   /* a part beaten */
    knockOut(3);
    character(4, 750, 1500); /* a part still up */
    CHECK(rows(ENEMY_SIDE, -1) == 1 << 4);
    pcEnemyInfoHp(&entities[4], &hp, &maxHp);
    CHECK(hp == 750 && maxHp == 1500);
    return 0;
}

static int markedTarget(void) {
    battle();
    character(3, 100, 900);
    character(4, 200, 900);
    character(5, 300, 900);
    CHECK(rows(ENEMY_SIDE, 4) == 1 << 4);
    knockOut(4);
    CHECK(rows(ENEMY_SIDE, 4) == 0);
    CHECK(rows(ENEMY_SIDE, -1) == ((1 << 3) | (1 << 5)));
    return 0;
}

static int unchangedRules(void) {
    battle();
    character(3, 100, 900);
    character(4, 100, 900);
    character(5, 100, 900);
    hidden[4] = 0x80;
    entities[5].m0_base.m34_monsterFlags = 0x400;
    CHECK(rows(ENEMY_SIDE, -1) == 1 << 3);
    /* an empty slot, whatever it holds */
    filled[3] = 0;
    CHECK(rows(ENEMY_SIDE, -1) == 0);
    return 0;
}

static int versusOpponent(void) {
    battle();
    /* player 2's screen: the opponent is the party, slots 0..2 (no
     * monsterFlags test there) */
    character(0, 800, 1200);
    character(1, 0, 1100);
    knockOut(1);
    character(2, 0, 1000); /* HP 0 alone */
    gear(5, 0, 30000);     /* the other side, not listed anyway */
    CHECK(rows(PARTY_SIDE, -1) == 1 << 0);
    entities[0].m0_base.m34_monsterFlags = 0x400; /* a party member is never tested for it */
    CHECK(listed(0, PARTY_SIDE, -1));

    /* player 1's screen against a formation: the enemies */
    battle();
    character(3, 0, 900);
    character(4, 60, 900);
    CHECK(rows(ENEMY_SIDE, -1) == 1 << 4);
    return 0;
}

int main(void) {
    if (livingEnemy() || defeatedEnemy() || multiPart() || markedTarget() || unchangedRules() || versusOpponent()) {
        return 1;
    }
    printf("enemyinfotest: %d checks passed\n", checks);
    return 0;
}
