/* Menu safe-point locals (game/menu/resume.c): out-of-range screen indices from a hostile save state must not read
 * or write outside screenLocals, while valid indices keep and restore locals unchanged. */
#include <limits.h>
#include <stdio.h>
#include <string.h>

void portTodo(const char* func, const char* why) { (void)func, (void)why; }

#include "../resume.c"

static int checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

int main(void) {
    static const s32 bad[] = {INT_MIN, -100, -1, PC_SAFE_SUB_COUNT, PC_SAFE_SUB_COUNT + 1, 10000, INT_MAX};
    u32 i;
    s32 a = 0x12345678, b = 0, outA = 0, outB = 0;
    u8 tag = 0x5A, outTag = 0;

    /* Valid round-trip is unchanged. */
    pcMenuChild(2);
    CHECK(pcMenuChildNow() == 2);
    pcMenuKeep(pcMenuChildNow(), 2, (u8*)&a, (s32)sizeof(a), &tag, (s32)sizeof(tag));
    pcMenuTake(pcMenuChildNow(), 2, (u8*)&outA, (s32)sizeof(outA), &outTag, (s32)sizeof(outTag));
    CHECK(outA == a && outTag == tag);

    /* Hostile sub indices and menuChild values stay in bounds and touch nothing. */
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        menuChild = bad[i];
        CHECK(pcMenuChildNow() == 0);
        b = 0x22222222;
        outB = 0x33333333;
        pcMenuKeep(bad[i], 1, (u8*)&b, (s32)sizeof(b));
        pcMenuTake(bad[i], 1, (u8*)&outB, (s32)sizeof(outB));
        CHECK(outB == 0x33333333);
    }

    printf("menuresumetest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
