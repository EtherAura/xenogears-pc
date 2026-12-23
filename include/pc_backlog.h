#ifndef PC_BACKLOG_H
#define PC_BACKLOG_H
#ifdef PLATFORM_PC
/*
 * The dialogue backlog's capture (port/src/system/backlog.c; xg-htn.57),
 * called by the game's text printer (src/main/dialog.c, engine/src/main/
 * dialog.c). Weak: programs that link the printer without the backlog.
 * Nothing here writes game state.
 *
 *   pcBacklogText  updateAndRenderTextForDialogWindow takes a window's next
 *                  text from its queue (a new text starts printing)
 *   pcBacklogLine  a glyph printed into the window's line image: the image
 *                  (stride halfwords a row, 13 rows), the glyph's x and width
 *                  (4-pixel units), its line and whether that line is the odd
 *                  one of its pair (bits 2-3)
 */
/* Weak for the callers only. The file that defines these says PC_BACKLOG_DEFINE
 * before this header: a weak declaration there would make its definitions
 * weak too, and a relocatable link with link-time optimisation loses a weak
 * definition on Windows (an engine's part of the executable with both,
 * port/CMakeLists.txt XG_ENGINE=both). */
#ifdef PC_BACKLOG_DEFINE
#define PC_BACKLOG_WEAK
#else
#define PC_BACKLOG_WEAK __attribute__((weak))
#endif
void pcBacklogText(const void* window) PC_BACKLOG_WEAK;
void pcBacklogLine(const void* window, const void* image, int stride, int x, int width, int line, int odd)
    PC_BACKLOG_WEAK;
/* The field's createDialogWindow and the battle's battleEvent_DisplayDialog
 * (src/battle_event/be_801E5160.c): the portrait the window shows with its
 * texts (portrait -1: none), and where it is in VRAM as its quad draws it (u0,
 * v0, clut and tpage of the POLY_FT4; mirrored: drawn flipped, on the window's
 * right). Said before the window's text prints. */
void pcBacklogPortrait(const void* window, int portrait, int u, int v, unsigned clut, unsigned tpage, int mirrored)
    PC_BACKLOG_WEAK;
/* A window of the port's own (the battle's Retry prompt, a versus battle's
 * prompt) whose text is not the game's: never kept. One of the field's
 * windows borrowed for a prompt (a minigame match's end) says so after it is
 * created, and is the game's again the next time the field creates it
 * (pcBacklogPortrait). */
void pcBacklogIgnore(const void* window) PC_BACKLOG_WEAK;
#endif
#endif
