/* The range check of a whole save (savecheck.h, xg-89ft.8): the fields of a
 * save block that the game uses as table indexes, pointer offsets, counts
 * and loop bounds once it has loaded the save, each bounded by what it
 * indexes.
 *
 * The audit behind the rules read the game C that runs after a
 * load: the menus (src/menu*), the field, the world map, the battle loader,
 * the battle, the battle result and port/src/game. Each rule below names the
 * code it protects. party.c's audit of the battle on foot (party.c:49-87)
 * applies here to all 11 records, not only to a versus party: a save's
 * current party picks any of them, and the battle result levels up the
 * reserve as well (br_801DE5C4.c:1379-1411).
 *
 * Left alone, because any value is safe (bits, switches, compares, sums,
 * clamped or masked values, or not read at all): stats and bonuses, HP and EP
 * (the battle clamps them on entry, b_800941A4.c:1364-1375; the menus print
 * them modulo 10), experience, status words, ability bits, item counts, the
 * ammo-count table, the joined-member and frame masks, the Gear flags, the
 * camera yaw, the vehicle mode, the battle script variables (targets only,
 * b_80079674.c:392), gameState 0x1648-0x16BF (copied, never read) and the
 * unnamed bytes. Not decided here, for want of a bound a save can be held
 * to: a Gear's weapon animation offsets m5D (b_800A8B0C.c:2862 indexes the
 * battle's effect container, battle data; real saves hold offsets no weapon
 * of the disc gives) and the field entry number (field variables 1 and 42,
 * f_8009DA1C.c:689 reads the current field's entry records). Those need a
 * bound where the game reads them.
 */

#include "savecheck.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "main/game_state.h"
#include "menu/menu.h"
#include "party_record.h"
#include "saves.h"

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "a save block is the PS1's layout, little-endian"
#endif

_Static_assert(sizeof(MenuSaveGame) == 0x1B5C && offsetof(MenuSaveGame, m99C_gears) == 0x99C &&
                   offsetof(MenuSaveGame, m100_gearNames) == 0x100 && sizeof(MenuSaveGear) == 0x3C &&
                   offsetof(MenuSaveGear, m2C_hp) == 0x2C && offsetof(MenuSaveGame, mE4C) == 0xE4C &&
                   offsetof(MenuSaveGame, m1024_worldmapPosition) == 0x1024,
               "the save game data's layout (include/menu/menu.h)");
_Static_assert(sizeof(MenuSaveSummary) == 0x100 && offsetof(MenuSaveSummary, m1C_partyMemberId) == 0x1C &&
                   offsetof(MenuSaveSummary, m23_slot) == 0x23,
               "the save summary's layout");

#define CHARACTERS 11      /* m26C_party[11], m16C0_abilities[11] */
#define GEARS 20           /* m978_gears[20] */
#define NAMES 31           /* m0_names[31]: 11 characters, then 20 Gears */
#define NAME_CODES 10      /* a name's u16 codes (0x14 bytes) */
#define BILLY 4
#define NONE 0xFF

#define SUMMARY CARD_SAVE_DATA                          /* MenuSaveSummary */
#define GEAR_RECORDS (CARD_SAVE_DATA + offsetof(MenuSaveGame, m99C_gears))
#define GEAR_NAMES (CARD_SAVE_DATA + offsetof(MenuSaveGame, m100_gearNames))
#define BLOCK1820 (CARD_SAVE_DATA + offsetof(MenuSaveGame, m1024_worldmapPosition))

static unsigned rd16(const uint8_t* p) { return p[0] | p[1] << 8; }
static uint32_t rd32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

/* gameState byte off as the block holds it: 0x1820-0x191F and 0x1920 on
 * (restoreSaveGameData, m_801E3088.c:801-803). */
static const uint8_t* state(const uint8_t* b, size_t off) {
    if (off >= CARD_SAVE_STATE_FROM) return b + CARD_SAVE_AT(off);
    return b + BLOCK1820 + (off - offsetof(GameState, m1820_worldmapPosition));
}
#define ST(field) state(b, offsetof(GameState, field))
#define FIELD_VAR(n) rd16(ST(m1930_fieldVarsBackup) + 2 * (n))

static int refuse(CardSaveWhy* why, const char* field, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
static int refuse(CardSaveWhy* why, const char* field, const char* fmt, ...) {
    if (why != NULL) {
        snprintf(why->field, sizeof(why->field), "%s", field);
        size_t n = strlen(why->field);
        memcpy(why->text, why->field, n);
        why->text[n++] = ' ';
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(why->text + n, sizeof(why->text) - n, fmt, ap);
        va_end(ap);
    }
    return 0;
}

static int passes(CardSaveWhy* why) {
    if (why != NULL) why->field[0] = why->text[0] = '\0';
    return 1;
}

static int limitOf(const CardSaveTables* t, int which) {
    return t != NULL && t->limit[which] > 0 ? t->limit[which] : 0;
}

/* An id of one of the disc's tables: below its limit, when the limit is known. */
static int idOk(const CardSaveTables* t, int which, unsigned id) {
    int limit = limitOf(t, which);
    return limit == 0 || id < (unsigned)limit;
}

/* A limit for the messages: its entries, or the table when unknown. */
static const char* below(const CardSaveTables* t, int which, char* buf, size_t size) {
    int limit = limitOf(t, which);
    if (limit == 0) {
        snprintf(buf, size, "the disc's table");
    } else {
        snprintf(buf, size, "%d entries", limit);
    }
    return buf;
}

/* ---- names ---------------------------------------------------------------------------------------------------- */

/* A name as the save keeps it (u16 character codes, 0 ends it) and as
 * decodeCharacterNames makes it (m_801C8D78.c:930-953, decodeCharacterCodes
 * dialog.c:384-398): each code reads the code table at code * 2 without a
 * bound, and the table has 0x144 entries (findCharacterCode's loop,
 * dialog.c:407). With the table known, the decoded text must keep its
 * terminator inside the name's 0x14 bytes: the copy back takes 0x14 bytes, and
 * a name without its 0 runs into the next one, the last into m26C_party[0],
 * whose bytes the printer's 0x0F escapes would read as indexes (dialog.c:743,
 * 769-772); and no byte below 0x10 (a control code) may come out of a glyph
 * (party.c nameOk does the same for a versus record). */
static int nameOk(const uint8_t* n, const uint8_t* codes, unsigned* badCode, const char** bad) {
    int bytes = 0;
    for (int j = 0; j < NAME_CODES; j++) {
        unsigned code = rd16(n + 2 * j);
        if (code == 0) break;
        if (code >= XG_PARTY_CODES) {
            *badCode = code;
            *bad = "is past the character-code table (0x144 codes)";
            return 0;
        }
        if (codes == NULL) continue;
        int a = codes[2 * code], c = codes[2 * code + 1];
        if (a == 0 && c == 0) break; /* a glyph that is none ends the text there */
        if (a == 0 && c < 0x10) {
            *badCode = code;
            *bad = "decodes to a control code (below 0x10)";
            return 0;
        }
        bytes += a != 0 ? 2 : 1;
        if (bytes > XG_PARTY_NAME - 1) {
            *badCode = code;
            *bad = "makes the name too long for its terminator (19 bytes)";
            return 0;
        }
    }
    return 1;
}

static int namesOk(const uint8_t* b, int first, int count, const CardSaveTables* t, CardSaveWhy* why) {
    for (int i = first; i < first + count; i++) {
        const uint8_t* n = i < CHARACTERS ? b + CARD_SAVE_NAMES + i * XG_PARTY_NAME
                                          : b + GEAR_NAMES + (i - CHARACTERS) * XG_PARTY_NAME;
        unsigned code = 0;
        const char* bad = "";
        if (!nameOk(n, t != NULL ? t->codes : NULL, &code, &bad)) {
            char field[64];
            snprintf(field, sizeof(field), "gameState.m0_names[%d]", i);
            return refuse(why, field, "has code 0x%x, which %s", code, bad);
        }
    }
    return 1;
}

/* ---- the summary ---------------------------------------------------------------------------------------------- */

static int summaryOk(const uint8_t* b, const CardSaveTables* t, CardSaveWhy* why) {
    const uint8_t* s = b + SUMMARY;
    /* The play time's digits (updatePlayTimeString, m_801C65F4.c:574-596): the
     * hundreds of hours are t / 21600000 with no bound, a glyph of the menu font for
     * the save screen (m_801E3088.c:1322-1326) and the main menu's clock
     * (g_playTimeInVsync, m_801C8D78.c:961): 0-9, so below 1000 hours. */
    uint32_t playTime = rd32(s + offsetof(MenuSaveSummary, m0_playTime));
    if (playTime >= 216000000u) {
        return refuse(why, "summary.m0_playTime", "= %lu vblanks: its first digit would be past the font's digits "
                      "(below 216000000)", (unsigned long)playTime);
    }
    /* The party's ids: names[id] (m_801E3088.c:1428-1429, 11 names) and the
     * font glyph id + 0x14E (m_801E3088.c:1337). 0xFF is an empty place. */
    for (int k = 0; k < 3; k++) {
        int id = s[offsetof(MenuSaveSummary, m1C_partyMemberId) + k];
        if (id >= CHARACTERS && id != NONE) {
            char field[64];
            snprintf(field, sizeof(field), "summary.m1C_partyMemberId[%d]", k);
            return refuse(why, field, "= %d: not a character id (0-10, or 0xFF for none)", id);
        }
    }
    /* The save's number: the card scan marks it used, processLoadSaveMenuSub6Sub2Var1[2][16]
     * (US, m_801C8D78.c:249-250), a write. */
    int slot = s[offsetof(MenuSaveSummary, m23_slot)];
    if (slot >= 16) {
        return refuse(why, "summary.m23_slot", "= %d: past the 16 save numbers a card row marks (0-15)", slot);
    }
    /* The summary's names are the characters' (m24_characterNames,
     * restored into m0_names[0..10]); the save screen decodes them too
     * (m_801E3088.c:1427-1434). */
    return namesOk(b, 0, CHARACTERS, t, why);
}

int cardSaveSummaryCheck(const uint8_t* b, const CardSaveTables* t, CardSaveWhy* why) {
    return summaryOk(b, t, why) ? passes(why) : 0;
}

/* ---- the characters ------------------------------------------------------------------------------------------- */

static int charactersOk(const uint8_t* b, const CardSaveTables* t, CardSaveWhy* why) {
    char field[64], lim[32];
    for (int c = 0; c < CHARACTERS; c++) {
        const uint8_t* r = b + CARD_SAVE_PARTY + c * sizeof(GameStateCharacter);
#define CF(name) snprintf(field, sizeof(field), "gameState.m26C_party[%d]." name, c)
        /* The command loadout names a character's own tables: the abilities
         * m16C0_abilities[11] and the record m26C_party[11], written
         * (b_800941A4.c:1392-1437, 1729-1730, 2933), the level-up data
         * (br_801DE5C4.c:1545-1598) and battleCommandsSetups[19]
         * (bld_801E4048.c:442). Real saves give one character another's (9: 2). */
        int loadout = r[offsetof(GameStateCharacter, m56_battleCommandLoadout)];
        if (loadout >= CHARACTERS) {
            CF("m56_battleCommandLoadout");
            return refuse(why, field, "= %d: past the 11 characters' tables (0-10)", loadout);
        }
        /* The Gear number: m978_gears[20] and the menu's m4C_perGear[20]
         * (m_801C65F4.c:342-344, m_801DBE54.c:295-306, m_801DE29C.c:338),
         * the field's and world map's Gear files (kernel.c:1115,
         * w_80070CFC.c:696). 0xFF: none. */
        int gear = r[offsetof(GameStateCharacter, mA0_gearNum)];
        if (gear >= GEARS && gear != NONE) {
            CF("mA0_gearNum");
            return refuse(why, field, "= %d: not a Gear (0-19, or 0xFF for none)", gear);
        }
        /* Levels: the experience table mBB0_expTable[level - 1]
         * (br_801DE5C4.c:1509, 1523), for the reserve too. */
        for (int k = 0; k < 2; k++) {
            int level = r[k == 0 ? offsetof(GameStateCharacter, m62_Level) : offsetof(GameStateCharacter, m63_Level2)];
            if (level < 1 || level > 99) {
                snprintf(field, sizeof(field), "gameState.m26C_party[%d].%s", c, k == 0 ? "m62_Level" : "m63_Level2");
                return refuse(why, field, "= %d: past the experience table (1-99)", level);
            }
        }
        /* Experience to the next level: 0 or less runs battle_result's
         * level-up loop on past level 99 (br_801DE5C4.c:1505-1527). */
        for (int k = 0; k < 2; k++) {
            size_t at = k == 0 ? offsetof(GameStateCharacter, m44_expToNextLevel)
                               : offsetof(GameStateCharacter, m48_expToNextLevel2);
            int32_t toNext = (int32_t)rd32(r + at);
            if (toNext < 1) {
                snprintf(field, sizeof(field), "gameState.m26C_party[%d].%s", c,
                         k == 0 ? "m44_expToNextLevel" : "m48_expToNextLevel2");
                return refuse(why, field, "= %ld: the level-up loop would run on past level 99 (1 or more)",
                              (long)toNext);
            }
        }
        /* The equipped weapon: the weapon table, its name and its
         * description (m_801E3088.c:333, sh_801CC720.c:756, m_801D3674.c:1409,
         * m_801DE29C.c:561). */
        int weapon = r[offsetof(GameStateCharacter, m6A_weaponModifier)];
        if (!idOk(t, CARD_LIMIT_WEAPONS, weapon)) {
            CF("m6A_weaponModifier[0]");
            return refuse(why, field, "= %d: past the weapons (%s)", weapon, below(t, CARD_LIMIT_WEAPONS, lim, sizeof lim));
        }
        /* Accessories: the accessory table, names and descriptions
         * (m_801E3088.c:277, sh_801CC720.c:780-805, m_801D3674.c:1430,
         * m_801DE29C.c:570). */
        for (int k = 0; k < 3; k++) {
            int acc = r[offsetof(GameStateCharacter, m74_accessorySlots) + k];
            if (!idOk(t, CARD_LIMIT_ACCESSORIES, acc)) {
                snprintf(field, sizeof(field), "gameState.m26C_party[%d].m74_accessorySlots[%d]", c, k);
                return refuse(why, field, "= %d: past the accessories (%s)", acc,
                              below(t, CARD_LIMIT_ACCESSORIES, lim, sizeof lim));
            }
        }
        /* Billy's guns and rounds: the ammo-count table through
         * gameStateAmmoByWeaponItem (gameState + 0x2286 + id), read and set to
         * 100 by the equipment menu (m_801DE29C.c:332-335), read and
         * decremented by the battle (spendBillyAmmo, party.c:59-62), and the
         * weapon table and names (m_801E3088.c:340-346, m_801D3674.c:1414).
         * 0 is none (the menu's old == 0 path); else inside the table,
         * ids 0x32-0x91, and a weapon. */
        if (c == BILLY) {
            for (int k = 0; k < 4; k++) {
                int id = r[offsetof(GameStateCharacter, m6F_equipment) + k];
                if (id != 0 && (id < 0x32 || id > 0x91 || !idOk(t, CARD_LIMIT_WEAPONS, id))) {
                    snprintf(field, sizeof(field), "gameState.m26C_party[%d].m6F_equipment[%d]", c, k);
                    return refuse(why, field, "= 0x%02x: Billy's rounds index the ammo-count table "
                                  "(0, or 0x32 up to the weapons' end and 0x91)", id);
                }
            }
        }
        /* AP per turn: apTurnDelayTicks[max][left], the AP marks
         * m908_apMarks[12], a combo's m2CC_comboInput[7] (party.c:63-65). */
        int ap = b[CARD_SAVE_ABILITIES + c * sizeof(GameStateSize20) + offsetof(GameStateSize20, m17_energyPerTurn)];
        if (ap < 1 || ap > 7) {
            snprintf(field, sizeof(field), "gameState.m16C0_abilities[%d].m17_energyPerTurn", c);
            return refuse(why, field, "= %d: the AP marks and combo inputs hold 1-7", ap);
        }
#undef CF
    }
    return 1;
}

/* ---- the Gears ------------------------------------------------------------------------------------------------ */

static int gearPart(const CardSaveTables* t, int which, int id, int g, const char* name, CardSaveWhy* why) {
    if (idOk(t, which, id)) return 1;
    char field[64], lim[32];
    snprintf(field, sizeof(field), "gameState.m978_gears[%d].%s", g, name);
    return refuse(why, field, "= %d: past the disc's table and its names (%s)", id, below(t, which, lim, sizeof lim));
}

static int gearsOk(const uint8_t* b, const CardSaveTables* t, CardSaveWhy* why) {
    for (int g = 0; g < GEARS; g++) {
        const uint8_t* s = b + GEAR_RECORDS + g * sizeof(MenuSaveGear);
        const uint8_t* e = s + offsetof(MenuSaveGear, m0_equip); /* GameStateGear 0x00-0x0F */
        /* Parts: restoreSaveGameData itself indexes the frame, armor,
         * engine and accessory tables for every Gear (m_801E3088.c:513, 532,
         * 544, 592, from :783-791), the gear shop prints the parts' names
         * (gs_801D1304.c:780-790, banks 45-47), and the accessories'
         * names and descriptions (m_801D3674.c:1435-1437, m_801DE29C.c:602). */
        if (!gearPart(t, CARD_LIMIT_GEAR_FRAMES, e[offsetof(GameStateGear, m2_frame)], g, "m2_frame", why) ||
            !gearPart(t, CARD_LIMIT_GEAR_ENGINES, e[offsetof(GameStateGear, m3_engine)], g, "m3_engine", why) ||
            !gearPart(t, CARD_LIMIT_GEAR_ARMORS, e[offsetof(GameStateGear, m8_armor)], g, "m8_armor", why)) {
            return 0;
        }
        for (int k = 0; k < 3; k++) {
            char name[32];
            snprintf(name, sizeof(name), "m9_accessorySlots[%d]", k);
            if (!gearPart(t, CARD_LIMIT_GEAR_ACCESSORIES, e[offsetof(GameStateGear, m9_accessorySlots) + k], g, name,
                          why)) {
                return 0;
            }
        }
        /* Weapons [0] and [3]: the Gear weapon table, names and descriptions
         * (m_801E3088.c:663, m_801DE29C.c:132, m_801D3674.c:1411, 1432); [1]
         * and [2] are only copied. */
        for (int k = 0; k <= 3; k += 3) {
            char name[32];
            snprintf(name, sizeof(name), "mC_weapon[%d]", k);
            if (!gearPart(t, CARD_LIMIT_GEAR_WEAPONS, e[offsetof(GameStateGear, mC_weapon) + k], g, name, why)) {
                return 0;
            }
        }
        /* Slot items (rounds of the Gears with slots, any Gear the field
         * copies onto them, f_80086D8C.c:429): the ammo-count table through
         * gameStateAmmoByGearItem (gameState + 0x22B6 + id), set to 100 by
         * the equipment menu (m_801DE29C.c:346-349) and decremented by the
         * battle (b_8009E268.c:368-402); the Gear weapon table
         * (m_801E3088.c:678-692, gs_801D1304.c:986) and names. 0 is none;
         * else inside the table, ids 2-0x61. */
        for (int k = 0; k < 4; k++) {
            int id = e[offsetof(GameStateGear, m4_slotItem) + k];
            if (id != 0 && (id < 2 || id > 0x61 || !idOk(t, CARD_LIMIT_GEAR_WEAPONS, id))) {
                char field[64];
                snprintf(field, sizeof(field), "gameState.m978_gears[%d].m4_slotItem[%d]", g, k);
                return refuse(why, field, "= 0x%02x: slot rounds index the ammo-count table (0, or 2 up to the "
                              "Gear weapons' end and 0x61)", id);
            }
        }
        /* HP: the battle prints it in five digits, the first HP / 10000 with
         * no bound, as glyph 0x67 + digit (b_800728B8.c:298-306, 226-227). */
        int32_t hp = (int32_t)rd32(s + offsetof(MenuSaveGear, m2C_hp));
        if (hp < 0 || hp > 99999) {
            char field[64];
            snprintf(field, sizeof(field), "gameState.m978_gears[%d].m60_hp", g);
            return refuse(why, field, "= %ld: the battle's five HP digits hold 0-99999", (long)hp);
        }
    }
    return 1;
}

/* ---- the inventories ------------------------------------------------------------------------------------------ */

typedef struct {
    size_t ids, counts;
    int slots, limit;
    const char* name;
    const char* what;
} Inventory;

static const Inventory inventories[] = {
    /* The item menu, shop and battle (m_801D9F98.c:202, 476, 486; sh_801CC720.c:1594; names bank 22, descriptions). */
    {offsetof(GameState, m2026_inventory0Ids), offsetof(GameState, m1F90_inventory0Counts), 150, CARD_LIMIT_ITEMS,
     "m2026_inventory0Ids", "items"},
    /* The equipment menu reads every slot's entry (m_801DE29C.c:168-172), the names and descriptions. */
    {offsetof(GameState, m1D9C_inventory1Ids), offsetof(GameState, m1D38_inventory1Counts), 100, CARD_LIMIT_WEAPONS,
     "m1D9C_inventory1Ids", "weapons"},
    {offsetof(GameState, m1EC8_inventory2Ids), offsetof(GameState, m1E00_inventory2Counts), 200,
     CARD_LIMIT_ACCESSORIES, "m1EC8_inventory2Ids", "accessories"},
    {offsetof(GameState, m2120_inventory3Ids), offsetof(GameState, m20BC_inventory3Counts), 100,
     CARD_LIMIT_GEAR_WEAPONS, "m2120_inventory3Ids", "Gear weapons"},
    {offsetof(GameState, m221A_inventory4Ids), offsetof(GameState, m2184_inventory4Counts), 150,
     CARD_LIMIT_GEAR_ACCESSORIES, "m221A_inventory4Ids", "Gear accessories"},
};

static int inventoriesOk(const uint8_t* b, const CardSaveTables* t, CardSaveWhy* why) {
    char field[64], lim[32];
    for (size_t k = 0; k < sizeof(inventories) / sizeof(inventories[0]); k++) {
        const Inventory* v = &inventories[k];
        const uint8_t* ids = state(b, v->ids);
        const uint8_t* counts = state(b, v->counts);
        for (int i = 0; i < v->slots; i++) {
            /* Every slot is read, empty ones too. 0 is empty; 0xFF with no
             * count is what the field's OP_8D leaves (f_80096214.c:93), which
             * the game's own saves have and the game indexes as it always has. */
            if (idOk(t, v->limit, ids[i]) || (ids[i] == NONE && counts[i] == 0)) continue;
            snprintf(field, sizeof(field), "gameState.%s[%d]", v->name, i);
            return refuse(why, field, "= %d: past the %s (%s)", ids[i], v->what, below(t, v->limit, lim, sizeof lim));
        }
    }
    /* The battle takes every inventory 1 slot of ids 0x32-0x48 as ammo into
     * battleAmmoItemIds[0x30] and battleAmmoItemCounts[0x30] with no count
     * bound (bld_801E4048.c:381-387): at most 0x30 such slots. */
    const uint8_t* ids1 = ST(m1D9C_inventory1Ids);
    int ammo = 0;
    for (int i = 0; i < 100; i++) ammo += ids1[i] >= 0x32 && ids1[i] < 0x49;
    if (ammo > 0x30) {
        return refuse(why, "gameState.m1D9C_inventory1Ids", "holds %d ammo slots (ids 0x32-0x48): the battle's ammo "
                      "list holds 48", ammo);
    }
    /* The accessory list of the equipment menu counts from 1 into
     * equipCandidateIds[200] (m_801DE29C.c:164, 236): at most 199 accessories
     * that qualify; an empty slot qualifies only through accessory 0, which
     * no one can equip. */
    const uint8_t* ids2 = ST(m1EC8_inventory2Ids);
    int held = 0;
    for (int i = 0; i < 200; i++) held += ids2[i] != 0;
    if (held > 199) {
        return refuse(why, "gameState.m1EC8_inventory2Ids", "holds %d accessories: the equipment menu's list holds "
                      "199", held);
    }
    return 1;
}

/* ---- where the game resumes ----------------------------------------------------------------------------------- */

#define FIELDS 730          /* field archives 04/B8 + 2n, both discs (extras/mapfield.h XG_FIELD_COUNT) */
#define WORLDMAP_MODES 19   /* worldmapModes[19] (w_80070CFC.c:215) */
#define MUSIC 74            /* musicLookupTable[74][2] (f_8008083C.c) */
#define MODE15_POSITIONS 3  /* worldmapMode15Positions[3] (w_8007CC6C.c) */
#define WAYPOINTS 8         /* the waypoint ship's tables (w_800834D0.c:20-21) */

static int resumeOk(const uint8_t* b, const CardSaveTables* t, CardSaveWhy* why) {
    char field[64];
    /* The current party: m26C_party[11], the party's files (kernel.c:1077-1087),
     * the world map's (w_80070CFC.c:693-716), the menus'
     * m30C_characterAvailable[16] (m_801C65F4.c:161), the names (dialog.c:769).
     * 0xFF is an empty place. */
    for (int k = 0; k < 3; k++) {
        int id = ST(m1D34_currentParty)[k];
        if (id >= CHARACTERS && id != NONE) {
            snprintf(field, sizeof(field), "gameState.m1D34_currentParty[%d]", k);
            return refuse(why, field, "= %d: not a character id (0-10, or 0xFF for none)", id);
        }
    }
    /* The field: below 0x400 (the low 14 bits) its archive is file
     * (id & 0xFFF) * 2 + 0xB8 (f_800775C0.c:432, 563; kernel.c:1238-1252),
     * read from the file table with no bound (filesystem.c:497). */
    unsigned fieldId = rd16(ST(m231A_fieldID));
    unsigned mode = rd16(ST(m2320_worldmapMode));
    int worldMap = (fieldId & 0x3FFF) >= 0x400;
    if (!worldMap && (fieldId & 0xFFF) >= FIELDS) {
        return refuse(why, "gameState.m231A_fieldID", "= 0x%04x: field %u is past the disc's %d fields", fieldId,
                      fieldId & 0xFFF, FIELDS);
    }
    /* A save on the world map resumes in mode m2320: worldmapModes[19] and
     * worldmapConfigs[20] (w_80070CFC.c:356-373, 669). Bit 0x8000 restores
     * the world map's state from a battle (w_80070CFC.c:347, 840), which a
     * load does not have; mode 0 sets defaults through
     * worldmapWaypointShipX[m1844[1]] (w_80070CFC.c:290-333). In a field,
     * m2320 is the entry number (field variable 42 replaces it,
     * f_80078B5C.c:788). */
    if (worldMap && (mode == 0 || mode >= WORLDMAP_MODES)) {
        return refuse(why, "gameState.m2320_worldmapMode", "= 0x%04x: a world map save resumes in mode 1-%d", mode,
                      WORLDMAP_MODES - 1);
    }
    /* Mode 15 indexes its positions, next modes, director lists, sounds and
     * stop points by m231E (w_8007CC6C.c:494-496, 561, 571-575, 704-706,
     * 987-1006); other modes only compare it. */
    unsigned start = rd16(ST(m231E_worldmapInitialPositionIndex));
    if (worldMap && mode == 15 && start >= MODE15_POSITIONS) {
        return refuse(why, "gameState.m231E_worldmapInitialPositionIndex", "= %u: mode 15 has %d starting places",
                      start, MODE15_POSITIONS);
    }
    /* World map positions: the chunk under a position is (z >> 11) * 16 +
     * (x >> 11) of worldmapChunks[256], unmasked, read and written
     * (getWorldChunkForPosition w_800907F4.c:1329-1349; w_80094A5C.c:1526-1540
     * writes it; w_8008BD1C.c:83-85, w_800834D0.c:1843-1845, 2777-2779).
     * Each coordinate 0-0x7FFF, the 16 x 16 chunks of the world. */
    static const struct {
        size_t off;
        const char* name;
    } positions[] = {
        {offsetof(GameState, m1820_worldmapPosition), "m1820_worldmapPosition[0]"},
        {offsetof(GameState, m1820_worldmapPosition) + 2, "m1820_worldmapPosition[1]"},
        {offsetof(GameState, m182C_vehiclePosition), "m182C_vehiclePosition[0]"},
        {offsetof(GameState, m182C_vehiclePosition) + 4, "m182C_vehiclePosition[2]"},
        {offsetof(GameState, m1844_waypointShipPosition), "m1844_waypointShipPosition[0]"},
        {offsetof(GameState, m1844_waypointShipPosition) + 2, "m1844_waypointShipPosition[1]"},
    };
    for (size_t k = 0; k < sizeof(positions) / sizeof(positions[0]); k++) {
        unsigned v = rd16(state(b, positions[k].off));
        if (v > 0x7FFF) {
            snprintf(field, sizeof(field), "gameState.%s", positions[k].name);
            return refuse(why, field, "= 0x%04x: past the world map's chunks (0-0x7FFF)", v);
        }
    }
    /* The waypoint ship's waypoint, once placed (m184A): its X and Z tables
     * of 8 (w_800834D0.c:1842-1857, 1896-1906, masked only when it moves on). */
    unsigned waypoint = rd16(ST(m1848_waypointShipWaypoint));
    if (rd16(ST(m184A_waypointShipPlaced)) != 0 && waypoint >= WAYPOINTS) {
        return refuse(why, "gameState.m1848_waypointShipWaypoint", "= %u: the ship's route has %d waypoints",
                      waypoint, WAYPOINTS);
    }
    /* The music to resume: musicLookupTable[74] and its file
     * (f_800775C0.c:439, f_8008083C.c:2101-2156). 0xFF is none. */
    unsigned music = rd16(ST(m2322_previouslyPlayingMusic));
    if (music >= MUSIC && music != NONE) {
        return refuse(why, "gameState.m2322_previouslyPlayingMusic", "= %u: past the %d music entries (or 0xFF)",
                      music, MUSIC);
    }
    /* Field variable 0, the story: the menu skips that many location lines
     * and copies 30 bytes (m_801C531C.c:532-563, at every menu,
     * m_801C65F4.c:435), and the world map scans tables that end at 0xFFFF
     * (w_80070CFC.c:663). */
    unsigned story = FIELD_VAR(0);
    int lines = limitOf(t, CARD_LIMIT_LOCATIONS);
    if (story >= 0xFFFF) {
        return refuse(why, "gameState.m1930_fieldVarsBackup[0]", "= %u: the world map's story tables end at 0xFFFF",
                      story);
    }
    if (lines != 0 && story >= (unsigned)lines) {
        return refuse(why, "gameState.m1930_fieldVarsBackup[0]", "= %u: the story's progress is past the disc's "
                      "%d location lines", story, lines);
    }
    /* Field variable 82, the disc: the menu asks for disc v + 1 with message
     * v * 3 - 0x7D (m_801C531C.c:500, m_801C65F4.c:790-795). */
    unsigned disc = FIELD_VAR(82);
    if (disc > 1) {
        return refuse(why, "gameState.m1930_fieldVarsBackup[82]", "= %u: the disc is 0 (disc 1) or 1 (disc 2)", disc);
    }
    /* Gold: the menu and the battle result print nine digits, the first
     * gold / 100000000 with no bound, as a font glyph into the digits'
     * polygons (fillStringDisplayBuffer m_801C65F4.c:599-616 for
     * m_801D3674.c:598-611, br_801DE5C4.c:821). */
    uint32_t gold = rd32(ST(m1924_gold));
    if (gold > 999999999u) {
        return refuse(why, "gameState.m1924_gold", "= %lu: more than the nine digits the game prints",
                      (unsigned long)gold);
    }
    return 1;
}

int cardSaveCheck(const uint8_t* b, const CardSaveTables* t, CardSaveWhy* why) {
    if (!summaryOk(b, t, why) || !namesOk(b, CHARACTERS, NAMES - CHARACTERS, t, why) || !charactersOk(b, t, why) ||
        !gearsOk(b, t, why) || !inventoriesOk(b, t, why) || !resumeOk(b, t, why)) {
        return 0;
    }
    return passes(why);
}

int cardSaveCheckGame(const GameState* game, const CardSaveTables* t, CardSaveWhy* why) {
    /* Lay out exactly the parts those checks read as buildSaveGameData
     * would. The card squeezes each Gear into a shorter record. */
    uint8_t b[CARD_SAVE_DATA + sizeof(MenuSaveGame)] = {0};
    memcpy(b + CARD_SAVE_PARTY, game->m26C_party, sizeof game->m26C_party);
    memcpy(b + CARD_SAVE_ABILITIES, game->m16C0_abilities, sizeof game->m16C0_abilities);
    for (int i = 0; i < GEARS; i++) {
        uint8_t* gear = b + GEAR_RECORDS + i * sizeof(MenuSaveGear);
        memcpy(gear, &game->m978_gears[i], sizeof(MenuSaveGearEquip));
        memcpy(gear + offsetof(MenuSaveGear, m2C_hp), &game->m978_gears[i].m60_hp, sizeof(int32_t));
    }
    const uint8_t* bytes = (const uint8_t*)game;
    memcpy(b + BLOCK1820, bytes + offsetof(GameState, m1820_worldmapPosition), sizeof(MenuSaveBlock1820));
    memcpy(b + CARD_SAVE_STATE, bytes + CARD_SAVE_STATE_FROM, CARD_SAVE_STATE_BYTES);
    return charactersOk(b, t, why) && gearsOk(b, t, why) && inventoriesOk(b, t, why) && resumeOk(b, t, why) &&
           passes(why);
}

/* ---- the disc's tables ---------------------------------------------------------------------------------------- */

int cardSaveBankIds(const uint8_t* bank, size_t size, int per) {
    if (bank == NULL || size < 4 || per < 1) return 0;
    uint32_t last = rd32(bank);
    if (last > 0xFFFF || 4 + 2 * ((size_t)last + 1) > size) return 0;
    return (int)((last + 1) / (uint32_t)per);
}

const uint8_t* cardSaveKernelBank(const uint8_t* text, int size, int k, int* bytes) {
    if (text == NULL || size < 8 || rd32(text) <= (uint32_t)k || 4 + 4 * ((uint32_t)k + 1) > (uint32_t)size) {
        return NULL;
    }
    uint32_t at = rd32(text + 4 + 4 * k);
    if (at >= (uint32_t)size) return NULL;
    *bytes = (int)((uint32_t)size - at);
    return text + at;
}

int cardSaveLocationLimit(const uint8_t* f, size_t size) {
    /* The text ends at its last newline (the file's size is not in its
     * bytes; its sector padding follows). */
    size_t end = 0;
    for (size_t i = 0; i < size;) {
        if (f[i] >= 0x80) {
            i += 2;
            continue;
        }
        if (f[i] == '\n') end = i + 1;
        i++;
    }
    if (end < 30) return 0;
    /* The walk of m_801C531C.c:540-560: value 0 copies from the start, value
     * n from after the n-th newline. */
    int limit = 1;
    for (size_t i = 0; i < end;) {
        if (f[i] >= 0x80) {
            i += 2;
            continue;
        }
        if (f[i++] == '\n') {
            if (i + 30 > end) break;
            limit++;
        }
    }
    return limit;
}

/* ---- an import ------------------------------------------------------------------------------------------------ */

int cardSaveRegionOfName(const char* name) {
    if (!strncmp(name, "BASLUS-00664", 12)) return 'U';
    if (!strncmp(name, "BISLPS-01160", 12)) return 'J';
    return 0;
}

int cardSaveBlockChecksumOk(const uint8_t* b) {
    unsigned sum = 0;
    for (int k = 0x100; k < 0x1FFF; k++) sum += b[k];
    return (sum & 0xFF) == b[0x1FFF];
}

int cardSaveImportOk(const char* name, const uint8_t* blocks, int nblocks, char* err, size_t errSize) {
    int region = cardSaveRegionOfName(name);
    if (region == 0) return 1; /* another game's save */
    /* The card scan lays out a tile per block the title frame names
     * (m_801C8D78.c:221-224, m4FAE_tileFiles[32]). */
    if (blocks[3] != nblocks) {
        snprintf(err, errSize, "the title frame says %d block%s, the save has %d", blocks[3],
                 blocks[3] == 1 ? "" : "s", nblocks);
        return 0;
    }
    CardSaveTables tables;
    memset(&tables, 0, sizeof(tables));
    if (region == cardGameRegion()) cardSaveGameTables(&tables);
    CardSaveWhy why;
    /* The scan reads the summary of every save; the load restores the block
     * only when its sum holds (m_801C8D78.c:1091-1100). */
    int ok = cardSaveBlockChecksumOk(blocks) ? cardSaveCheck(blocks, &tables, &why)
                                            : cardSaveSummaryCheck(blocks, &tables, &why);
    if (!ok) snprintf(err, errSize, "%s", why.text);
    return ok;
}
