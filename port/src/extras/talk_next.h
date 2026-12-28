#ifndef PORT_EXTRAS_TALK_NEXT_H
#define PORT_EXTRAS_TALK_NEXT_H

/*
 * Which line a person of a field room would say first if the player talked to
 * them now, read from the room's script (talk_next.c). Plain C types and no
 * include: game-side code without the standard headers includes this too.
 */

#ifdef __cplusplus
extern "C" {
#endif

enum {
    XG_TALK_NONE,   /* the routine ends, or stays where it is for good, without a line */
    XG_TALK_LINE,   /* it comes to a line: its number in the room's text */
    XG_TALK_UNSURE, /* it depends on something the reader does not know or does not follow */
};

enum { XG_TALK_VARIABLES = 0x400, XG_TALK_ROUTINES = 32, XG_TALK_BAGS = 5, XG_TALK_NOBODY = 0xFF };

/* The room and what its script can ask about, as the game holds them. Nothing of it is written. */
typedef struct {
    const unsigned char* code;         /* the script's commands */
    int size;                          /* their bytes */
    int actors;
    const unsigned short* routines;    /* where each routine starts in code: XG_TALK_ROUTINES an actor */
    const unsigned char* unsignedBits; /* the script's first 128 bytes: a bit a variable, set: unsigned */
    const short* variables;            /* XG_TALK_VARIABLES of them */
    int partyCharacter[3];             /* who is in each party place (XG_TALK_NOBODY: nobody) */
    int partyActor[3];                 /* and which actor that is in this room (XG_TALK_NOBODY: none) */
    unsigned int available;            /* a bit a character: can be taken into the party */
    int gold;
    /* The items by kind (an item's number / 256): for each place the item's number in its kind and how many there
     * are. The five kinds have 150, 100, 200, 100 and 150 places. */
    const unsigned char* itemIds[XG_TALK_BAGS];
    const unsigned char* itemCounts[XG_TALK_BAGS];
} XgTalkWorld;

/* What a routine of an actor comes to first if it starts now (a talk starts routine 2): XG_TALK_LINE with the line's
 * number in *line, XG_TALK_NONE or XG_TALK_UNSURE (*line is -1 then). */
int xgTalkNext(const XgTalkWorld* w, int actor, int routine, int* line);

/* The command that made the same reading unsure, 0xFE00 + n for the command n after 0xFE, and its place in the code
 * in *place. -1 (and place -1) when the reading is sure, or there is no such actor or routine to start with. */
int xgTalkUnsureCommand(const XgTalkWorld* w, int actor, int routine, int* place);

#ifdef __cplusplus
}
#endif

#endif /* PORT_EXTRAS_TALK_NEXT_H */
