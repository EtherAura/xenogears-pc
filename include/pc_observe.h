#ifndef PC_OBSERVE_H
#define PC_OBSERVE_H
#ifdef PLATFORM_PC
/* Optional observers, absent when extras are disabled. No game state writes. */
/* Weak for the callers only. The file that defines these says PC_OBSERVE_DEFINE
 * before this header: a weak declaration there would make its definitions
 * weak too, and a relocatable link with link-time optimisation loses a weak
 * definition on Windows (an engine's part of the executable with both,
 * port/CMakeLists.txt XG_ENGINE=both). */
#ifdef PC_OBSERVE_DEFINE
#define PC_OBSERVE_WEAK
#else
#define PC_OBSERVE_WEAK __attribute__((weak))
#endif
void pcObserveOp(int field, int actor, int slot, int routine, int pc, int op, int ext) PC_OBSERVE_WEAK;
void pcObserveWindow(const void* window, int field, int actor, int dialog) PC_OBSERVE_WEAK;
void pcObserveText(const void* window) PC_OBSERVE_WEAK;
void pcObserveLine(const void* window, const void* image, int stride, int x, int width, int line, int odd) PC_OBSERVE_WEAK;
#endif
#endif
