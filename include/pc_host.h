#ifndef PC_HOST_H
#define PC_HOST_H
#ifdef PLATFORM_PC
/*
 * The platform layer's services that the game C calls (src/, engine/src and
 * port/src/game): one declaration each, for both engines (engine/include
 * forwards here), plain C types only so that the platform files defining
 * them include it too, and a declaration that disagrees with its definition
 * stops the build. The platform's own headers (port/src/system/hw.h, cd/cd.h,
 * ...) declare them again for the platform; the topical services are in their
 * pc_*.h (pc_gameplay.h, pc_arena.h, pc_wide.h, ...).
 */

#ifdef __cplusplus
extern "C" {
#endif

/* Options and start-up (port/src/system/options.c): an XG_* option's value
 * (NULL when unset), the boot the platform asked for, a start or soft reset
 * pending at the kernel's loop, the process-lifetime boot splash bypass after
 * a player reset, and the start's state and music. */
const char* portOption(const char* name);
int portBootMode(void);
/* Only the kernel menu started by Extras has a way back to the hub. */
int portTakeDebugMenu(void);
int portTitleWithoutMovie(int prevMode, int mode); /* a return to the title from Extras */
void portRequestExtras(void);
int portStartPending(void);
int portSoftResetPending(void);
void portNotePlayerSoftReset(void);
int portBypassBootSplash(void);
void portStartState(void);
int portStartMusic(int music);
/* A scene replay runs (port/src/system/start.h). */
int portSceneReplayActive(void);

/* The game's memory (port/src/system/memory.c): the PS1 heap's bounds, and a
 * mode's modules reset as their overlay loads (portResetModule: common.h). */
unsigned char* portHeapStart(void);
unsigned char* portHeapEnd(void);
void portResetGameMode(int mode);
/* The game's own stack (port/src/system/gamestack.c): its unused part
 * cleared at the kernel's start; the bounds the game's stacks lie in (on
 * Windows the executable's image, which the TEB names while the game runs:
 * every stack is a static array in it). */
void gameStackScrub(void);
void portGameStackBounds(__UINTPTR_TYPE__* low, __UINTPTR_TYPE__* high);
/* The run's random seed (port/src/system/libc.c). */
unsigned int portRandSeed(void);

/* The clock (port/src/system/hw.c): vblanks so far, the virtual clock in
 * seconds, and its hold (safe points take no time), deferral and settling. */
unsigned int hwVSyncCount(void);
double hwNow(void);
void hwClockHold(int on);
void hwClockDefer(int on);
void hwClockSettle(void);
/* Pictures between two vblanks (port/src/system/libetc.c): draw one while the
 * game's next frame waits; mark a flip. */
void pcVSyncBetween(void (*draw)(void));
void pcVSyncFlipMark(void);

/* The game's LZSS (port/src/game/main/lzss.c): whether the first `size`
 * bytes at `src` hold a whole stream of at least `least` bytes. */
int pcLzssWhole(const void* src, unsigned int size, unsigned int least);

/* The disc (port/src/cd): the boot's file tables, a field the disc image
 * lacks, the regional files and movies (cd/regional.c); a sector (2352 bytes)
 * of the image in the drive, read past the drive: 0 without one. */
int cdReadRawSector(int lba, unsigned char out[2352]);
void cdBootTables(unsigned char* fileTable, unsigned short* directoryTable);
void cdFieldNotOnDisc(int field);
int pcRegionalFile(int index, const unsigned char* table, const unsigned short* dirs, void* copy);
int pcRegionalBatch(void* commands, int first, const unsigned char* table, const unsigned short* dirs);
/* Japanese cutscene audio: for a scene of US Disc 2 that the JP game plays
 * without XA audio, the JP script's sound sequence (0xFF: none), or its
 * music; -1 to play the movie as it is. */
int pcRegionalFieldMovieSound(int field, int stream);
int pcRegionalFieldMovieMusic(int field, int stream);
void regionalMovieBegin(int lba);
void regionalMovieEnd(void);
void regionalMovieFrame(int frame);
/* The movie pack's frames (port/src/gpu/moviepack.c). */
void moviePackBegin(int disc, int stream, int first);
void moviePackEnd(void);
void moviePackFrame(int frame, int x0, int y0, int x1, int y1, int rgb24);
void moviePackSlice(int frame, int x0, int y0, int x1, int y1, int fx0, int fy0, int fx1, int fy1, int rgb24);

/* The GPU (port/src/gpu): smoothing in effect now (interpolation.c); the
 * frame buffer read back (vram.c); the picture's frame-time readings held
 * (libgpu.c). */
int interpolationEnabled(void);
void gpuReadVram(unsigned short* dst);
void gpuReadVramPart(unsigned short* dst, int x, int y, int w, int h);
int hiresScaleNow(void);
void pcGpuQuiet(int on);

/* Speedup (port/src/system/battlespeed.c, fieldspeed.c): a battle frame's
 * wait and text, a field movie playing. */
void battleSpeedBattleFrame(int wait, unsigned int text);
void fieldSpeedMovie(int on);

/* Save states (port/src/system/savestate.c): the game thread parks at a safe point. */
void stateSafePark(void);

/* The sweeps (port/src/system/sweeplog.c; XG_SWEEP): on, the picture lines
 * on, and one log line. */
int portSweepEnabled(void);
int portSweepPictureEnabled(void);
void portSweepLog(const char* tag, const int* values, int count);

#ifdef __cplusplus
}
#endif

#endif /* PLATFORM_PC */
#endif /* PC_HOST_H */
