/*
 * A release's Linux executable starts on systems older than the one it is
 * built on (xg-4ecyi).
 *
 * glibc 2.43 gave the functions below a second version, the same results
 * without the old SVID error handling. A program linked with it asks for the
 * new ones, and a system with glibc 2.42 or older then refuses to start it
 * ("version `GLIBC_2.43' not found"): SteamOS 3.8 has 2.41, Debian 13 too.
 * Nothing else in the executable needs more than 2.38.
 *
 * So the link sends the calls here (cmake/deb.cmake, --wrap), and these ask
 * for the first version, which every x86-64 glibc has. Compared in glibc 2.43
 * over every float (acosf, asinf, sqrtf, log10f, acoshf, atanhf, coshf, sinhf)
 * and 768 million pairs each (atan2f, remainderf, remainder): the same bits,
 * but for the sign of the NaN that acosf, asinf and log10f give for a number
 * they have no answer to.
 * packaging/steamdeck_release.py refuses an executable that asks for a newer
 * function than SteamOS has, so a call to another one is found before a
 * release goes out.
 *
 * Compiled without link-time optimisation (the .symver lines name symbols the
 * optimiser does not see) and only for a release's own build.
 */
#include <features.h>

#if defined(__GLIBC__) && defined(__x86_64__) && __GLIBC_PREREQ(2, 43)
#define FIRST(type, name, params, args)                                    \
    extern type first_##name params;                                       \
    __asm__(".symver first_" #name "," #name "@GLIBC_2.2.5");              \
    type __wrap_##name params;                                             \
    type __wrap_##name params { return first_##name args; }
#else /* one version here: the system's own */
#define FIRST(type, name, params, args)                                    \
    extern type __real_##name params;                                      \
    type __wrap_##name params;                                             \
    type __wrap_##name params { return __real_##name args; }
#endif

FIRST(float, acosf, (float x), (x))
FIRST(float, acoshf, (float x), (x))
FIRST(float, asinf, (float x), (x))
FIRST(float, atan2f, (float y, float x), (y, x))
FIRST(float, atanhf, (float x), (x))
FIRST(float, coshf, (float x), (x))
FIRST(float, log10f, (float x), (x))
FIRST(double, remainder, (double x, double y), (x, y))
FIRST(float, remainderf, (float x, float y), (x, y))
FIRST(float, sinhf, (float x), (x))
FIRST(float, sqrtf, (float x), (x))
