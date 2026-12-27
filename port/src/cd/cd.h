#ifndef PORT_CD_H
#define PORT_CD_H

/*
 * The CD-ROM drive (port/src/cd): the player's disc image, a drive that
 * answers controller commands with the PS1's interrupt timing, and LIBCD on
 * top of it as the game uses it.
 * The optional Speedup setting accelerates ordinary data loads to 8x and
 * preserves streamed/movie/audio timing. It is off by default.
 *
 * Settings (environment):
 *   XG_CD_SPEED   multiplier for data loads (ReadN, seeks, Pause/Stop/spin-up
 *                 times); default 1 = the real drive. Streamed reads (ReadS,
 *                 XA-ADPCM) always run at the real rate. Speedup raises the
 *                 ordinary data-load multiplier to at least 8.
 *   XG_CD_LOG     1: log commands and interrupts to stderr; 2: sectors too.
 *   XG_DISC2      the second disc's image (default: the other disc found
 *                 beside the first, whatever its name: swap.c); settings.ini
 *                 disc2, which the settings menu sets
 *   XG_DISC_SWAP  auto (default): swap discs when the game asks; manual: F2
 *                 (or the menu) only; settings.ini disc_swap
 */

#include <stdint.h>

#define CD_RAW_SECTOR 2352

/* Open the disc image (.cue, or a raw 2352-byte-sector .bin) as the disc in
 * the drive. Returns 1 on success. Called by main.c at startup. */
int cdOpenDisc(const char* cuePath);

/* Defer background file-cache warming during startup so disk/memory traffic
 * does not contend with Vulkan and module init; call cdWarmDefer(0) once
 * startup is ready to launch any deferred disc warm threads. */
void cdWarmDefer(int on);

/* Swap discs: the shell opens, the new image goes in, and the drive reports
 * it as the PS1 does (stat bit 4 until a Nop). Returns 1 on success. */
int cdChangeDisc(const char* cuePath);

/* swap.c: the game's second disc. cdOpenDisc records the first disc and
 * finds the other one (XG_DISC2, else the other disc's image beside it,
 * found by what is on it). Each swap, including a reset, checks the other
 * image again against the mounted disc's region and number. The game gets
 * it when it waits for the shell to open (XG_DISC_SWAP=auto, default), or
 * cdSwapDisc puts it in at any time. */
void cdSwapInit(const char* firstDisc);
#ifndef __ANDROID__
struct CdPlaylist;
/* Open the first image with the verified other image supplied to cdSwapInit.
 * The opener registers swap state only after it has opened the drive image. */
int cdSwapOpenPlaylist(const struct CdPlaylist* pair, int (*openDisc)(const char*));
#endif
int cdSwapDisc(void);                  /* open the shell, put in the other disc; 1 on success */
int cdSwapWanted(void);                /* the game waits for a disc: it stopped the drive and polls the shell */
int cdSwapRequest(void);               /* F2 and the menu: cdSwapDisc only while wanted; -1 when not wanted */
/* The settings menu's question (port/src/ui): 1 once per wait when the game
 * waits for the other disc, swaps are automatic and the image failed to
 * verify or open, or a new search found none. The player chooses one
 * (cdSwapSetOther, then cdSwapRequest), or the wait goes on. */
int cdSwapTakeMissing(void);
int cdSwapOtherNumber(void);           /* the disc not in the drive: 1, 2; 0 if the one in it is unknown */
/* The other disc put in for a reset (the extras' cutscene replay starts the
 * game on the disc its scene wants: system/options.c portStartPrepare): no
 * shell event, as if swapped while the console was off (cdInsertDisc). */
int cdSwapForReset(void);
int cdInsertDisc(const char* cuePath);
void cdSwapNoteCommand(uint8_t com);   /* drive.c: each controller command, for the automatic swap */
/* The settings menu (port/src/ui): the image in the drive (0) and the other
 * one (1, NULL if none); another other disc ("" for the default found beside
 * the first; 0 if unreadable or an incompatible disc pair), kept as disc2
 * (not a descriptor's /proc/self/fd path: the Android activity keeps that one);
 * a rejected selection leaves the existing path/settings intact; one set
 * while the game waits goes in at its next poll (automatic swaps).
 * Automatic swaps on or off. */
const char* cdSwapPath(int which);
int cdSwapSetOther(const char* path);
int cdSwapAutomatic(void);
void cdSwapSetAutomatic(int on);

/* boot.c: a run that starts on disc 2 uses that disc's file tables, as its
 * own executable would (kernelMain passes main's embedded tables; the first
 * call, at power-on, acts, and later ones only after cdBootTablesReload).
 * cdBootDiscNumber: the disc in the drive (the n of "DS0n_XENOGEARS", 1-9),
 * 0 if not a Xenogears disc. */
void cdBootTables(uint8_t* fileTable, uint16_t* directoryTable);
int cdBootDiscNumber(void);
/* The next cdBootTables (a soft reset after cdSwapForReset) reads the tables
 * of the disc in the drive, whichever it is. */
void cdBootTablesReload(void);

/* Number of sectors on the disc (LBA 0 = 00:02:00), 0 without a disc. */
int cdDiscSectorCount(void);
int cdDiscIsJapanese(void); /* mounted image, including private preview drives */
/* The image in the drive keeps 2048 bytes of each sector (a cooked .iso): its movies' sound is partly filled in
 * (cd_internal.h discCooked). */
int cdDiscCooked(void);

/* Read the raw 2352-byte sector at `lba`. Returns 1 on success. */
int cdReadRawSector(int lba, uint8_t out[CD_RAW_SECTOR]);

/* MD5 fingerprint of the mounted PS1 disc (32 lowercase hex digits + NUL):
 * boot executable name from SYSTEM.CNF (fallback PSX.EXE) followed by its
 * header+body bytes (u32@28 + 2048 for PS-X EXE, else whole file).
 * Returns 1 on success, 0 if no disc is mounted or unreadable. */
int cdDiscFingerprint(char out[33]);

/* world.c: a drive of a world of its own, for the extras (the gallery plays
 * movies from a disc image of its own with the game's own video player). It
 * has its own disc, LIBCD state (callbacks, interrupts, the CD audio mix),
 * streaming ring, XA decoder history, regional movie state (the movie playing
 * and its frame, which the gallery reads its captions by) and movie video
 * state (a movie streamed from another image); its commands are not seen by the
 * automatic disc swap or the slowdown replay. Swap it in only inside a world
 * of its own (port/src/system/world.h): its events wait on that world's queue
 * and its XA audio goes to that world's SPU (cdWorldSpuInput turns the SPU's
 * CD input on there, as CdInit does). The drive the game uses, and its disc,
 * are not touched. cdWorldSwap puts it in place and, called again, back. */
typedef struct CdWorld CdWorld;
CdWorld* cdWorldCreate(const char* discPath); /* NULL: the image cannot be read */
void cdWorldDestroy(CdWorld* w);
void cdWorldSwap(CdWorld* w);
void cdWorldSpuInput(void);

/* The CD audio mix of CdMix (L->L, L->R, R->R, R->L; 0x80 = 1.0), for the
 * SPU's CD input. */
void cdGetAudioMix(uint8_t atv[4]);

#endif /* PORT_CD_H */
