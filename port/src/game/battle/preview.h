#ifndef PORT_GAME_BATTLE_PREVIEW_H
#define PORT_GAME_BATTLE_PREVIEW_H

/*
 * The battle viewer's way into the battle module (preview.c, PC only): a
 * native battle inside an extras world (port/src/extras/battle_preview.c),
 * its actions played and its frames captured. Plain C types, so the extras
 * need no game header. The battle's own hooks into the viewer
 * (battlePreviewLoading and the rest) are in include/pc_game.h.
 */

int battlePreviewStart(int character, int arena, int enemySet, int gear);
void battlePreviewEnemy(int id, int gear);
int battlePreviewPlay(int slot, int target, int kind, int id, int program, int full);
int battlePreviewTurn(int slot, int target, const unsigned char* actions, int count, int full);
int battlePreviewInfo(int slot, int* out);
int battlePreviewCommands(int slot, int* types, int* flags);
int battlePreviewActive(void);
void battlePreviewFrame(int countOnly);
int battlePreviewPresentation(int slot, int full);
void battlePreviewDump(void);
void battlePreviewCapture(void (*capture)(void*, int, int), void* data);

#endif /* PORT_GAME_BATTLE_PREVIEW_H */
