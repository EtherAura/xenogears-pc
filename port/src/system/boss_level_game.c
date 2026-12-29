/* The match of a gauntlet's fight (boss_level.h) from the running game: the
 * disc's attack tables, the story's party from the hero maker, and the party
 * that fights. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "boss_level.h"
#include "card/saves.h"
#include "gametext.h"
#include "gauntlet.h"

/* Every fighter's attack rows: directory 0x0C, file 3, from these members on. */
enum { BATTLE_DIR = 0x0C, ATTACKS = 3, FOOT_MEMBER = 5, GEAR_MEMBER = 17 };

/* The story step (xgHeroStoryLevel) at which each character has joined the party for good. */
static const short joins[11] = {8, 24, 8, 52, 155, 105, 209, 187, 179, 234, 340};

static PcBossAttacks attacks;
static int haveAttacks;

static int readRows(GtImage* image, int member, void* rows, size_t bytes) {
    int size, got = 0;
    uint8_t* packed = gtImageMember(image, BATTLE_DIR, ATTACKS, member, &size);
    uint8_t* data = packed != NULL ? gtLzss(packed, size + GT_MEMBER_SLACK, &got) : NULL;
    int ok = data != NULL && got >= (int)bytes;
    if (ok) memcpy(rows, data, bytes);
    free(packed);
    free(data);
    return ok;
}

/* Read once, from either disc of this region (heroes_game.c). */
static int readAttacks(void) {
    int disc = gtCurrentDisc();
    for (int i = 0; i < 2 && !haveAttacks; i++, disc = 3 - disc) {
        GtImage* image = gtRetailImage(disc);
        if (image == NULL || strcmp(gtImageRegion(image), cardGameRegion() == 'J' ? "JP" : "US") != 0) continue;
        int ok = 1;
        for (int id = 0; id < 11 && ok; id++) ok = readRows(image, FOOT_MEMBER + id, attacks.foot[id], sizeof attacks.foot[id]);
        for (int gear = 0; gear < XG_HERO_GEARS && ok; gear++) {
            ok = readRows(image, GEAR_MEMBER + gear, attacks.gear[gear], sizeof attacks.gear[gear]);
        }
        haveAttacks = ok;
    }
    return haveAttacks;
}

/* Member k of a party record. */
static int recordFighter(PcBossFighter* out, const XgPartyRecord* party, int k, int gears) {
    GameStateCharacter c;
    GameStateSize20 moves;
    GameStateGear gear;
    memcpy(&c, party->m10_characters[k], sizeof c);
    memcpy(&moves, party->m1FC_abilities[k], sizeof moves);
    if (gears && !pcBossGear(&gear, xgHeroGameTables(), c.mA0_gearNum, party->m3B8_gearEquip[k])) return 0;
    return pcBossFighter(out, &c, &moves, gears ? &gear : NULL, &attacks);
}

static int makeHeroes(const XgHeroLoadout* loadout, XgPartyRecord* out) {
    uint8_t codes[XG_PARTY_CODE_TABLE];
    return xgHeroMakeLoadout(out, xgHeroGameTables(), loadout, xgPartyGameCodes(codes) ? codes : NULL, NULL) == XG_PARTY_OK;
}

/* A character as the story has them at this level. Fei stands in for one who joins later. */
static int storyFighter(PcBossFighter* out, int id, int level, int gears) {
    XgPartyRecord party;
    XgHeroLoadout one = {.party = {{level >= xgHeroStoryLevel(joins[id]) ? id : 0, XG_PARTY_NONE, XG_PARTY_NONE}, level},
                         .shops = XG_HERO_STORY};
    return makeHeroes(&one, &party) && recordFighter(out, &party, 0, gears);
}

/* Ready-made heroes count at their levels with the story's equipment, whatever they wear. */
static int storyHeroes(const XgHeroLoadout* loadout, XgPartyRecord* out) {
    XgHeroLoadout plain = {.party = loadout->party, .shops = XG_HERO_STORY};
    memcpy(plain.levels, loadout->levels, sizeof plain.levels);
    return makeHeroes(&plain, out);
}

static int gameFighter(PcBossFighter* out, int id, int gears) {
    const GameStateCharacter* c = &gameState.m26C_party[id];
    if (gears && c->mA0_gearNum >= XG_HERO_GEARS) return 0;
    return pcBossFighter(out, c, &gameState.m16C0_abilities[id], gears ? &gameState.m978_gears[c->mA0_gearNum] : NULL,
                         &attacks);
}

static int makeMatch(PcBossMatch* match, int level, const unsigned char party[3], int gears, const XgHeroLoadout* heroes) {
    XgPartyRecord made;
    memset(match, 0, sizeof *match);
    if (!readAttacks() || (heroes != NULL && !storyHeroes(heroes, &made))) return 0;
    for (int i = 0; i < 3; i++) {
        PcBossFighter* now = &match->now[match->count];
        int id = party[i], k = 0;
        if (id >= 11) continue;
        if (!storyFighter(&match->then[match->count], id, level, gears)) return 0;
        while (heroes != NULL && k < made.m3_count && made.m4_members[k] != id) k++;
        if (heroes == NULL ? !gameFighter(now, id, gears) : k == made.m3_count || !recordFighter(now, &made, k, gears)) return 0;
        match->count++;
    }
    return match->count > 0;
}

void pcBossLevelBattle(void) {
    PcBossMatch match;
    unsigned char party[3];
    const XgHeroLoadout* heroes;
    int gears, level = pcGauntletBossLevel(party, &gears, &heroes);
    int made = level > 0 && makeMatch(&match, level, party, gears, heroes);
    if (level > 0) {
        fprintf(stderr, made ? "gauntlet: the boss is as hard as for the story's party of level %d\n"
                             : "gauntlet: no story party of level %d to go by: the boss stays as in the story\n", level);
    }
    pcBossLevelSet(made ? &match : NULL);
}
