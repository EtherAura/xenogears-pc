/*
 * The swap behind CD_SWAP (cd_internal.h): a world's part exchanged with a
 * file's state, byte for byte. A file of its own so that a test of one part
 * links it without world.c and every other part.
 */

#include "cd_internal.h"

#include <string.h>

void cdSwapBytes(void* a, void* b, size_t n) {
    unsigned char tmp[512];
    unsigned char* x = a;
    unsigned char* y = b;
    while (n > 0) {
        size_t k = n < sizeof(tmp) ? n : sizeof(tmp);
        memcpy(tmp, x, k);
        memcpy(x, y, k);
        memcpy(y, tmp, k);
        x += k;
        y += k;
        n -= k;
    }
}
