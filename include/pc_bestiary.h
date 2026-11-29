#ifndef PC_BESTIARY_H
#define PC_BESTIARY_H

#ifdef PLATFORM_PC
/* Weak for the callers only. The file that defines these says PC_BESTIARY_DEFINE
 * before this header: a weak declaration there would make its definitions
 * weak too, and a relocatable link with link-time optimisation loses a weak
 * definition on Windows (an engine's part of the executable with both,
 * port/CMakeLists.txt XG_ENGINE=both). */
#ifdef PC_BESTIARY_DEFINE
#define PC_BESTIARY_WEAK
#else
#define PC_BESTIARY_WEAK __attribute__((weak))
#endif
/* The extras' bestiary (port/src/extras/bestiary_record.c): an enemy of
 * set `set` (0D/2+2n), type id `type`, showed itself in a battle (defeated
 * 0) or the party defeated it (1). A record of the player's own, beside
 * settings.ini; nothing the game reads. Weak: a build without the extras has
 * none, and the battle code then calls nothing. */
void pcBestiaryNote(int set, int type, int defeated) PC_BESTIARY_WEAK;
/* 1 when that record says the party has defeated this enemy type before
 * (on this disc and region): the enemy info window's "HP once beaten"
 * rule (port/src/game/battle/enemyinfo.c). Weak as above. */
int pcBestiaryKnown(int set, int type) PC_BESTIARY_WEAK;
#endif

#endif
