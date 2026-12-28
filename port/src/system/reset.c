/*
 * The soft reset. Start+Select+L1+R1 (the game's softReboot) shuts the
 * hardware down and calls startKernel, the PS1 executable's entry point: it
 * clears main's BSS (0x800592BC-0x8006FAF0 US), resets the stack and enters
 * kernelMain. Main's data keeps what the game wrote into it, as on the PS1.
 *
 * On the PC, startKernel unwinds to main() (port/src/main.c), which calls
 * portSoftReset and then kernelMain again. After regionalMovieEnd and
 * main's reset, etcSoftReset lets ResetCallback start afresh (callbacks,
 * the vblank count) and apiSoftReset frees the previous game's events.
 * pcWideSetMode restores the kernel screen before portStartPrepare,
 * pcArenaSoftReset and transitionSpeedReset. pcGameplayBattleReset drops a
 * pending roll or retry and battleSpeedReset ends the battle's name holds.
 * precisionStateLoaded clears the exact vertex positions and any open draw,
 * and pcGameplaySetSpritePrecise(0) the sprites' extra precision a field
 * frame may have left on. retailMemForget and achievementsReset come last.
 * The hardware (VRAM, SPU RAM, the drive, the clock) carries on, as it does
 * on the PS1.
 */

#include "cd/regional.h"
#include <stdio.h>

#include "pc_wide.h"
#include "system.h"

void portClearModuleBss(const char* name);
void portResetModule(const char* name);
int netplayActive(void) __attribute__((weak));
void portStartPrepare(void); /* options.c: a start the extras asked for (its disc) */
void pcArenaSoftReset(void) __attribute__((weak)); /* arena.c: a Battle arena match starts again (its disc) */
void retailMemForget(void) __attribute__((weak)); /* retailmem.c: the reads by PS1 address */
void achievementsReset(void) __attribute__((weak)); /* achievements.c: reset runtime counts on soft reset */
void transitionSpeedReset(void) __attribute__((weak)); /* fieldspeed.c: Speedup transitions' marks */
void pcGameplayBattleReset(void) __attribute__((weak)); /* gameplay.c: the pending battle's class */
void battleSpeedReset(void) __attribute__((weak)); /* battlespeed.c: the last battle frame and its names */
void precisionStateLoaded(void) __attribute__((weak)); /* gte/precision.c: the exact vertex positions, emptied */
void pcGameplaySetSpritePrecise(int on) __attribute__((weak)); /* gameplay.c: the sprites' extra precision */

void portSoftReset(void) {
    regionalMovieEnd();
    fprintf(stderr, "xenogears: soft reset\n");
    /* An online rematch boots the negotiated match again. Restore the
     * initial main data as well as BSS so a previous fight cannot seed the
     * next one (Clang and GCC can place zero-initialized statics differently). */
    if (netplayActive != NULL && netplayActive()) {
        portResetModule("main");
    } else {
        portClearModuleBss("main");
    }
    memorySoftReset();
    etcSoftReset();
    apiSoftReset();
    pcWideSetMode(PC_WIDE_KERNEL); /* Field speed must not hurry the loads or the boot logo. */
    portStartPrepare();
    if (pcArenaSoftReset != NULL) {
        pcArenaSoftReset();
    }
    if (transitionSpeedReset != NULL) {
        transitionSpeedReset(); /* a reset inside a marked transition never reaches the game's end of it */
    }
    if (pcGameplayBattleReset != NULL) {
        pcGameplayBattleReset();
    }
    if (battleSpeedReset != NULL) {
        battleSpeedReset();
    }
    if (precisionStateLoaded != NULL) {
        precisionStateLoaded(); /* a reset inside the field's draw never reaches the end that closes it */
    }
    if (pcGameplaySetSpritePrecise != NULL) {
        pcGameplaySetSpritePrecise(0); /* a reset inside a field frame never reaches the end that switches it off */
    }
    if (retailMemForget != NULL) {
        retailMemForget();
    }
    if (achievementsReset != NULL) {
        achievementsReset();
    }
}
