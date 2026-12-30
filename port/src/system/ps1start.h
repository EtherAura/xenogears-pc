#ifndef PORT_SYSTEM_PS1START_H
#define PORT_SYSTEM_PS1START_H

#include "ps1state.h"

/* Arm one field boot. On failure, leave the game and any earlier request
 * alone and give the player a sentence in why. The command line has read
 * the file and checked the image before the drive opens. */
int ps1StartRequest(const char* path, char* why, size_t size);
int ps1StartRequestOnDisc(const Ps1StateBytes* file, const char* image, const char* exe, char* why, size_t size);

/* options.c: prepare the disc, select field mode, then apply the room
 * after initGameState. A port save state load supersedes the request. */
int ps1StartPending(void);
void ps1StartPrepare(void);
int ps1StartBootMode(void);
int ps1StartState(void);
void ps1StartCancel(void);

#endif /* PORT_SYSTEM_PS1START_H */
