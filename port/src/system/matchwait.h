#ifndef PORT_MATCHWAIT_H
#define PORT_MATCHWAIT_H

/*
 * The wait between asking for a match and its first picture.
 *
 * A match from the menu and each rematch start the game again (arena.c,
 * gauntlet.c, netplay.c): its boot, the disc drive's start, seeks and reads,
 * the battle's staging field, then the battle's own files. That is some 900
 * vblanks, 15 seconds, with nothing to see and nothing to hear. The player
 * keeps the picture they came from (gpu/vk_present.c presents nothing), and
 * those vblanks run on the stepped clock (hw.h), as fast as the machine can.
 * The game counts as many of them as before: only the clock on the wall
 * reads less.
 *
 * Nothing heard is hurried or cut. The sound output holds from the ask on
 * (spu/output.h spuOutputHold); with the match's own first note it plays
 * again and the clock goes back to real time, the picture still held until
 * the glass shatters. Battling again has no glass: it is shown from the
 * first frames of its main loop on. Nor has a minigame: the wait is over
 * before its field loads, which then fades in as the story's does.
 *
 * Where the clock is stepped already (XG_CLOCK=step; an online session, whose
 * loads take no time and whose vblanks both players' machines hold to real
 * time) only the picture is held.
 */

void matchWaitBegin(void);  /* a match or a rematch is asked for */
void matchWaitBooted(void); /* its boot begins: a note from here on is the match's own */
void matchWaitFrames(void); /* and its first frames are its first picture */
void matchWaitNote(void);   /* spu.c: the game's sound driver started a voice */
void matchWaitFrame(void);  /* savestate.c: a main loop's safe point, once a frame */
void matchWaitVBlank(void); /* arena.c, every vblank */
void matchWaitEnd(void);    /* its first picture is there, or it won't come */
int matchWaitHeld(void);    /* the picture is held */

#endif /* PORT_MATCHWAIT_H */
