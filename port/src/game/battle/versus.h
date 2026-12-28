#ifndef PORT_GAME_BATTLE_VERSUS_H
#define PORT_GAME_BATTLE_VERSUS_H

/*
 * Between versus.c (player 2 commands an enemy formation) and mirror.c
 * (player 2 commands a copy of player 1's party): the label and text helpers
 * versus.c has, and the mirror's steps versus.c runs. include/pc_arena.h has
 * the hooks the battle calls.
 */

#define VERSUS_LABEL 24 /* game-text bytes of a label */

/* practice.c: the result above Rematch / Leave and who chooses. */
typedef struct {
    const char* line;
    const char* log;
    int players; /* prompt rows, zero outside a match */
    int solo;    /* one player can choose on either pad */
} VersusEnding;
VersusEnding pcVersusEnding(u8 result);

/* versus.c */
int pcVersusChooseMonsterTurn(u8 entity, s32 status); /* 1 if the choice finished the turn */
int pcVersusActionPromptActive(void);                     /* waiting for enemy attack or target input */
void pcVersusWord(u8* out, const char* s);                /* fixed words in the narrow font's codes */
void pcVersusGameText(u8* out, const u8* s, s32 max);     /* a string of the game's, at most max bytes */
void pcVersusShowLabel(const u8* s);                      /* the acting entity's name label (window 5) */
void pcVersusHideLabel(void);
/* enemyinfo.c */
void pcBattleRosterHud(void);
void pcBattleRosterHudReset(void);

/* mirror.c */
void pcVersusMirrorSetup(void); /* pcVersusBattleSetup: the formation as the mirror wants it */
void pcVersusMixedItems(int side, unsigned char* inventory);
void pcVersusMixedUseItem(int side, int item);
const unsigned char* pcVersusSavedPortrait(int entity, const unsigned short** palette);
void pcVersusMirrorEnd(void);   /* pcVersusBattleEnd: what the mirror loaded, freed */
void pcVersusMirrorLabel(void); /* pcVersusDraw, each frame: player 2's name label kept up for its turn */
int pcVersusHudSide(void);      /* zero-based side this screen shows */
/* the enemy info window in a versus battle (enemyinfo.c): the first slot of
 * the side it lists (3 player 2's, 0 the party on player 2's screen), and a
 * slot's name in currentBattleSpecificStrings */
int pcVersusInfoFirst(void);
int pcVersusInfoName(int slot);
/* mixeditems.c: a side's item lists (ARENA_ROSTER_ITEMS counts and ids, the battle's layout) as plain data */
void pcVersusMixedListItems(const u8* counts, const u8* ids, u8* inventory); /* per-id totals, capped at 99 */
void pcVersusMixedListUse(u8* counts, u8* ids, int item); /* one used; the id cleared at count 0 */

#endif
