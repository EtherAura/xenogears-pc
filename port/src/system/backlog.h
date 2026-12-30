#ifndef PORT_BACKLOG_H
#define PORT_BACKLOG_H

/*
 * The dialogue backlog (backlog.c; xg-htn.57): the text the game has shown,
 * kept so it can be read again (port/src/ui/backlog.cpp draws it). Off by
 * default; dialogue_backlog in settings.ini, F1 > Language & text >
 * Dialogue backlog.
 *
 * What is kept: every text the game's printer puts in a window on the field,
 * on the world map and in a battle's event dialogue (src/main/dialog.c, both
 * engines: include/pc_backlog.h), as the printed pixels of its lines (names,
 * numbers, Japanese, text packs and translations as they were shown), its
 * counterpart in the second language when available, and a movie's captions
 * as text. Menus and the port's own prompts are not kept;
 * nor are the extras' sandboxes. A text the same as the one before it (the
 * world map's place names, a line said again) is kept once.
 *
 * A field text or a battle's story line whose window showed a portrait keeps
 * that face too: copied from VRAM (gpuReadVram, as the window's quad samples
 * it: its CLUT, mirrored when the window put it on the right) when the text's
 * first glyph makes its entry, once per portrait on each of the two screens
 * (backlogFaceCount), so the bug fixes' portrait (pcGameplayPortraitTim,
 * applied before the field's upload) is as shown. A portrait
 * set's picture, which replaces the face only as the quad draws, is looked
 * up by the same keys (portraitPackImage) and kept in its place. After the
 * player switches or reloads the portrait sets (PortraitPackStats.generation
 * moves), or turns their pictures off or on (portraits from the texture pack,
 * replacements withheld), each face is made again the next time its portrait
 * shows, in the same memory: entries keep a good pointer, and show it as the
 * window draws it now.
 *
 * Host state: what the player saw, never in a save state. The game thread
 * only (the printer, the movie's frames, and the menu that shows it, which
 * runs inside the vblank): the faces are written and read on it, so a face
 * is whole before any entry points at it.
 */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BACKLOG_ENTRIES 256 /* the newest kept */
#define BACKLOG_LINE 13     /* a text row's pixel lines: the printer's line image (11 of glyph and the outline) */

enum { BACKLOG_FIELD, BACKLOG_WORLDMAP, BACKLOG_BATTLE, BACKLOG_MOVIE };

typedef struct {
    uint32_t serial;        /* 1, 2, ... in the order the texts came; used again after an entry dropped as said twice */
    uint32_t made;          /* 1, 2, ... too, and never used again: which entry this is */
    int kind;               /* BACKLOG_* */
    int story;              /* the story's step when the text began, or -1: not of the player's own story */
    int room;               /* the room it was shown in, or -1 for none */
    int rows;               /* text rows */
    int width;              /* pixels: the widest row's printed width */
    int stride;             /* bytes from one pixel line to the next */
    const uint8_t* pixels;  /* rows * BACKLOG_LINE pixel lines: 0 clear, odd the letters, even the outline */
    uint16_t body, outline; /* the printer's colours then (fontPalettes, 15-bit) */
    const char* text;       /* a caption (BACKLOG_MOVIE: UTF-8; no pixels) */
    int portrait;           /* the speaker's portrait id the window showed, or -1 for none */
    const uint32_t* face;   /* its face: BACKLOG_FACE x BACKLOG_FACE RGBA (alpha 0 clear), NULL for none */
} BacklogEntry;

/* A field window's portrait (src/field createDialogWindow): 64x64 at the
 * window's left, its text 0x44 pixels right of it (the game's own offset). A
 * battle's is drawn in the backlog the same way. */
#define BACKLOG_FACE 64
#define BACKLOG_FACE_TEXT 0x44

/* The faces copied so far (one per screen, portrait id and the way it was shown):
 * how many, for the tests. Emptied with the backlog (backlogClear). */
int backlogFaceCount(void);

/* The setting: 1 on, 0 off (the default; nothing is kept). */
int backlogChosen(void);
void backlogSetChosen(int on); /* saved; off also forgets what was kept */

int backlogCount(void);
/* index 0 the oldest kept, backlogCount() - 1 the newest; 0 past the end.
 * The pointers stay good until the next text comes or the backlog clears. */
int backlogGet(int index, BacklogEntry* out);
/* The reviewer asks for a source by name (gameTextDialogueSources) in a
 * window of width pixels. Falls back to backlogGet's printed version. A
 * translated image stays valid until the entry changes or is laid out again
 * at another width. The Extras always use the original capture. */
int backlogRead(int index, const char* source, int width, BacklogEntry* out);
/* The same from the other end: the newest (0), the one before it (1), up to
 * BACKLOG_NEWEST - 1. */
#define BACKLOG_NEWEST 24
int backlogNewest(int back, BacklogEntry* out);
void backlogClear(void);

/* port/src/cd/regional.c, at each movie frame: the caption shown now (NULL
 * or "" for none). */
void backlogCaption(const char* utf8);

/* The controls that open it (port/src/ui/menu.cpp uiRequestBacklog), with
 * the option on: pad.c's key events (H, unmodified, when no PS1 button has
 * it: 1 when it took the key) and each vblank's buttons (Select+Square). */
int backlogKey(int scancode, int mod);
void backlogPad(unsigned buttons);
/* selectchord.c: on the screens whose text is kept, with the option on,
 * Select is the port's chord button (Select+Square is not the game's). */
int backlogHoldsSelect(void);

#ifdef __cplusplus
}
#endif

#endif /* PORT_BACKLOG_H */
