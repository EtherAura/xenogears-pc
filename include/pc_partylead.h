#ifndef PC_PARTYLEAD_H
#define PC_PARTYLEAD_H

#ifdef PLATFORM_PC
/* Who leads each place in the party in a story battle (system/partylead.c). */
enum { PC_LEAD_YOU, PC_LEAD_PLAYER2, PC_LEAD_COMPUTER };
int pcPartyLead(int place);
int pcPartyPad2Playing(void); /* at least one place belongs to player 2 */
int pcPartyKeyboard2(void);   /* a story battle wants the keyboard on pad 2 */

/* The party's command loop (game/battle/versus.c). */
int pcPartyTurnPlace(void); /* 0 to 2, or -1 between turns and in versus battles */
int pcPartyTurnPad2(void);  /* player 2's turn with the second pad connected */
#endif

#endif
