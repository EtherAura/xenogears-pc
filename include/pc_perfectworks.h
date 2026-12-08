#ifndef PC_PERFECTWORKS_H
#define PC_PERFECTWORKS_H

/*
 * Perfect Works Build's features, played by the port's own C (PLATFORM_PC; port/src/system/perfectworks.c).
 *
 * Perfect Works Build 0.11.4 (a fan mod of the US release) changes the game's program as well as its data. The
 * port runs its own code, so each of PW's code changes is written here again as our own C, from PW's documents
 * and from what PW's program was measured to do (docs/pwb/: the catalog; xg-mrj.4), none of PW's code included.
 * A feature is on when the player's disc carries the PW part it belongs to and the Perfect Works setting is on
 * (pcPerfectWorks). Where PW's program does not do what PW's documents say (a defect found while measuring it),
 * the feature plays as PW ships it, unless the Perfect Works fixes setting is on (pcPerfectWorksFixes).
 *
 * Game C tests a feature where it changes: under PLATFORM_PC, `if (pcPerfectWorks(PW_X)) { ... } else
 * { retail }`. Without a PW disc every test is false and the game is the release.
 */

enum PwFeature {
    /* PW's bug fixes (in every preset, the story ones too) */
    PW_DEF_UP_FIX,
    PW_BILLY_AMMO,
    PW_CHARGE_REFUEL,
    PW_DEUS_FIX,
    /* the party and items rebalance: battle rules */
    PW_DEFENCE_STATUS,
    PW_STATUS_TIMERS,
    PW_EFFECT_SEPARATION,
    PW_STATUS_MESSAGES,
    PW_ELLY_ETHER,
    PW_WITHER_WEAKEN,
    PW_PIERCE,
    PW_RESIST_WEAK,
    PW_DIVVY_UP,
    PW_DEFEND_AP,
    PW_GEAR_EFFECT_ORDER,
    PW_ATK_DEF_MODS,
    PW_DAMAGE_FORMULA,
    PW_NO_DAMAGE_CAP,
    PW_CHUCHU_CRIT,
    PW_DRIVE_BONUS,
    PW_WELTALL_ATTACK,
    PW_HYPER_POINTS,
    PW_GEAR_ETHER_AMP,
    PW_BOOSTER,
    /* the party and items rebalance: menus */
    PW_DRIVES,
    PW_GEAR_PARTS,
    /* menu fixes */
    PW_GEAR_SHOP_ETHER_AMP,
    PW_NAME_TRAILING_S,
    /* presentation */
    PW_NO_BATTLE_FLASHES,
    PW_JP_CONTROLS,
    PW_FAST_TEXT,
    PW_FMV_SUBTITLES,
    PW_BATTLE_DIALOGUE,
    /* the Basic arena (Battling) and its Gears' names */
    PW_ARENA_BASIC,
    PW_NAMES,
    /* the world map */
    PW_HALF_ENCOUNTERS,
    PW_STORY_MODE,
    PW_FEATURES
};

/* 1 when the disc carries the feature's part and the Perfect Works setting is on. */
int pcPerfectWorks(int feature);

/* The Perfect Works fixes setting: PW's defects play as PW's documents describe (1), or as PW ships them (0). */
int pcPerfectWorksFixes(void);

/* PW's data that game C copies in whole where the release's copy lists stop short (PW_NAMES: battlingGearNames,
 * 1064 bytes), as the disc holds it: copies `size` bytes into out and returns size when the feature is on and the
 * data was read from the disc, else 0 and out is left alone. */
int pcPerfectWorksData(int feature, void* out, int size);

/* The game's decompression of a sprite table with words drawn as pictures (game/main/lzss.c mallocAndDecompress):
 * on a PW disc with the original words chosen, that table with the release's words (port/src/system/wordpictures.c),
 * in the game's heap; NULL: decompress the disc's as it is. */
unsigned char* pcWordPicturesMember(void* src, int flags);

#endif /* PC_PERFECTWORKS_H */
