#include "system/newgameplus.h"

#include <stddef.h>
#include <string.h>

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* Copy the run of fields from first through last, including both. */
#define COPY_FIELDS(type, dst, src, first, last)                                                \
    memcpy((u8*)(dst) + offsetof(type, first), (const u8*)(src) + offsetof(type, first),       \
           offsetof(type, last) + sizeof((src)->last) - offsetof(type, first))

void newGamePlusCarry(GameState* now, const GameState* old, unsigned what) {
    /* OPX_D0 will fill slots 9 and 10 again. Their progress goes back to
     * the original member, who still needs the original weapon. */
    for (int i = 0; i < 9; i++) {
        int source = i;
        if (i == 2 && (old->m22B6_gameFlags & 0x2000)) source = 9;
        if (i == 6 && (old->m22B6_gameFlags & 0x1000)) source = 10;

        GameStateCharacter* member = &now->m26C_party[i];
        const GameStateCharacter* saved = &old->m26C_party[source];
        GameStateSize20* abilities = &now->m16C0_abilities[i];
        const GameStateSize20* learned = &old->m16C0_abilities[source];
        if (what & NGPLUS_LEVELS) {
            COPY_FIELDS(GameStateCharacter, member, saved, m3A_killCount, m52_MaxMP);
            member->m55_deathblowLearnRate = saved->m55_deathblowLearnRate;
            COPY_FIELDS(GameStateCharacter, member, saved, m58_attack, m5F_evadePercentage);
            COPY_FIELDS(GameStateCharacter, member, saved, m62_Level, m63_Level2);
            COPY_FIELDS(GameStateCharacter, member, saved, m77_baseWeight, m79_weightTenths);
            member->m4C_HP = member->m4E_MaxHP;
            member->m50_MP = member->m52_MaxMP;
            abilities->m17_energyPerTurn = learned->m17_energyPerTurn;
        }
        if (what & NGPLUS_EQUIPMENT) {
            const GameStateCharacter* original = &old->m26C_party[i];
            COPY_FIELDS(GameStateCharacter, member, original, m0_weaponStatusMask, m4_weaponSlots);
            COPY_FIELDS(GameStateCharacter, member, original, m6A_weaponModifier, m6F_equipment);

            COPY_FIELDS(GameStateCharacter, member, saved, m28_attackBonus, m32_accessoryFlags);
            memcpy(member->m74_accessorySlots, saved->m74_accessorySlots, sizeof member->m74_accessorySlots);
            member->mA1_deathblowLearnBonus = saved->mA1_deathblowLearnBonus;
            /* setupStatusMenuForCharacter1 fills the odd words. The others hold battle status. */
            member->m7C_statusFlags[1] = saved->m7C_statusFlags[1];
            member->m7C_statusFlags[3] = saved->m7C_statusFlags[3];
            member->m84_statusFlags2[1] = saved->m84_statusFlags2[1];
            member->m84_statusFlags2[3] = saved->m84_statusFlags2[3];
            member->m84_statusFlags2[5] = saved->m84_statusFlags2[5];
        }
        if (what & NGPLUS_DEATHBLOWS) {
            memcpy(member->m90_deathblowProgress, saved->m90_deathblowProgress, sizeof member->m90_deathblowProgress);
            abilities->m0_unlockedAbilitiesBitField[0] = learned->m0_unlockedAbilitiesBitField[0];
            abilities->m0_unlockedAbilitiesBitField[2] = learned->m0_unlockedAbilitiesBitField[2];
        }
        if (what & NGPLUS_ETHER) {
            abilities->m0_unlockedAbilitiesBitField[1] = learned->m0_unlockedAbilitiesBitField[1];
            abilities->m0_unlockedAbilitiesBitField[3] = learned->m0_unlockedAbilitiesBitField[3];
        }
    }

    /* computeGearStatusStats derives Gear 7 from member 7. */
    for (int i = 0; i < COUNT(now->m978_gears); i++) {
        if (what & (i == 7 ? NGPLUS_LEVELS : NGPLUS_GEARS)) {
            GameStateGear* gear = &now->m978_gears[i];
            *gear = old->m978_gears[i];
            gear->m60_hp = gear->m64_maxHp;
            gear->m38_fuel = gear->m3A_maxFuel;
        }
    }
    if (what & NGPLUS_GOLD) {
        now->m1924_gold = old->m1924_gold;
    }
    if (what & NGPLUS_EQUIPMENT) {
        COPY_FIELDS(GameState, now, old, m1D38_inventory1Counts, m1EC8_inventory2Ids);
    }
    if (what & NGPLUS_GEARS) {
        COPY_FIELDS(GameState, now, old, m20BC_inventory3Counts, m221A_inventory4Ids);
        /* Searches pass gaps and additions reuse them. Leave a free slot for the story weapon. */
        for (int i = 0; i < COUNT(now->m2120_inventory3Ids); i++) {
            if (now->m2120_inventory3Ids[i] == 43) {
                now->m2120_inventory3Ids[i] = 0;
                now->m20BC_inventory3Counts[i] = 0;
            }
        }
    }
    if (what & (NGPLUS_EQUIPMENT | NGPLUS_GEARS)) {
        memcpy(now->m22B8_ammoCounts, old->m22B8_ammoCounts, sizeof now->m22B8_ammoCounts);
    }
    if (what & NGPLUS_ITEMS) {
        u8 totals[109] = {0};
        int used = 0;
        /* Keep the new game's story items first. Replace its ordinary items with the save's. */
        for (int carry = 0; carry < 2; carry++) {
            const GameState* list = carry ? old : now;
            for (int i = 0; i < COUNT(list->m2026_inventory0Ids); i++) {
                int id = list->m2026_inventory0Ids[i];
                int count = list->m1F90_inventory0Counts[i];
                /* The field treats either zero as free. Scan past gaps and clear both bytes below. */
                if (id == 0 || id >= COUNT(totals) || count == 0) continue;
                int ordinary = id <= 69 || (id >= 72 && id <= 75);
                if (ordinary != carry) continue;

                /* As in addItemToInventoryList, add duplicates to the first stack up to 99. */
                if (totals[id] == 0) now->m2026_inventory0Ids[used++] = id;
                count += totals[id];
                totals[id] = count > 99 ? 99 : count;
            }
        }
        memset(now->m2026_inventory0Ids + used, 0, sizeof now->m2026_inventory0Ids - used);
        for (int i = 0; i < COUNT(now->m2026_inventory0Ids); i++) {
            now->m1F90_inventory0Counts[i] = totals[now->m2026_inventory0Ids[i]];
        }
    }
}
