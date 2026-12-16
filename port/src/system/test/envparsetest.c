/* An XG_* int switch's long brought into an int's range before it is
 * narrowed (system/env.h's envIntClamp): a value in range is itself, one
 * below or above is the bound, and on LP64 a long past int's range (which a
 * plain (int) cast would wrap: 4294967297 to 1) is the bound too. Also the
 * bounds of its readers: XG_WIDE_GUARD and XG_DOF_OWN_MARGIN in
 * [0, INT_MAX / 2], XG_PRESENT_STALL in [0, INT_MAX / 32], XG_GAUNTLET_MAX
 * in [0, the gauntlet's 160 fights].
 *
 * It also pins today's reading of a value by env.h's ...Of parsers: envIntOf
 * (decimal and 0x hex, def when none, text after it ignored, saturation past
 * a long), envFlagOf and envFlagOrOf (the off words), envLevelOf and
 * envNumberOf, so a change to the parser shows up as a failing check. */
#include <limits.h>
#include <stdio.h>

#include "system/env.h"

static int checks;
#include "test/check.h"

int main(void) {
    /* In range: itself, the bounds included. */
    CHECK(envIntClamp(5, 0, 10) == 5);
    CHECK(envIntClamp(0, 0, 10) == 0);
    CHECK(envIntClamp(10, 0, 10) == 10);
    CHECK(envIntClamp(-3, -5, 5) == -3);
    /* Below lo, above hi. */
    CHECK(envIntClamp(-1, 0, 10) == 0);
    CHECK(envIntClamp(11, 0, 10) == 10);
    CHECK(envIntClamp(INT_MIN, -5, 5) == -5);
    CHECK(envIntClamp(INT_MAX, -5, 5) == 5);
    /* The long's extremes. */
    CHECK(envIntClamp(LONG_MAX, 0, 10) == 10);
    CHECK(envIntClamp(LONG_MIN, 0, 10) == 0);
    CHECK(envIntClamp(LONG_MAX, 0, INT_MAX / 2) == INT_MAX / 2);
    CHECK(envIntClamp(LONG_MIN, 0, INT_MAX / 2) == 0);
    CHECK(envIntClamp(LONG_MAX, INT_MIN, INT_MAX) == INT_MAX);
    CHECK(envIntClamp(LONG_MIN, INT_MIN, INT_MAX) == INT_MIN);
#if LONG_MAX > INT_MAX
    /* Past int's range: the bound, never the wrapped value. */
    CHECK(envIntClamp((long)INT_MAX + 2, 0, INT_MAX / 2) == INT_MAX / 2);
    CHECK(envIntClamp(4294967297L, 0, INT_MAX / 2) == INT_MAX / 2);
    CHECK(envIntClamp(4294967296L, 0, INT_MAX / 2) == INT_MAX / 2);
    CHECK(envIntClamp((long)INT_MIN - 2, 0, INT_MAX / 2) == 0);
    CHECK(envIntClamp(-4294967295L, 0, INT_MAX / 2) == 0);
    CHECK(envIntClamp((long)INT_MAX + 2, INT_MIN, INT_MAX) == INT_MAX);
    CHECK(envIntClamp(4294967297L, 0, 160) == 160);
#endif

    /* XG_WIDE_GUARD and XG_DOF_OWN_MARGIN: [0, INT_MAX / 2]; the defaults
     * and every value that fits stay as they were, a negative one is 0. */
    CHECK(envIntClamp(128, 0, INT_MAX / 2) == 128);
    CHECK(envIntClamp(8, 0, INT_MAX / 2) == 8);
    CHECK(envIntClamp(0, 0, INT_MAX / 2) == 0);
    CHECK(envIntClamp(-7, 0, INT_MAX / 2) == 0);
    CHECK(envIntClamp(INT_MAX / 2, 0, INT_MAX / 2) == INT_MAX / 2);
    CHECK(envIntClamp(INT_MAX, 0, INT_MAX / 2) == INT_MAX / 2);
    /* XG_GAUNTLET_MAX: [0, 160]; 0 (and a negative value) is no cap. */
    CHECK(envIntClamp(0, 0, 160) == 0);
    CHECK(envIntClamp(-1, 0, 160) == 0);
    CHECK(envIntClamp(1, 0, 160) == 1);
    CHECK(envIntClamp(160, 0, 160) == 160);
    CHECK(envIntClamp(161, 0, 160) == 160);
    CHECK(envIntClamp(LONG_MAX, 0, 160) == 160);
    CHECK(envIntClamp(LONG_MIN, 0, 160) == 0);

    /* XG_PRESENT_STALL: [0, INT_MAX / 32], so watchPresent's stallBase * 16
     * and the doubling of a stallLimit below it stay within int; the default
     * 120 and every value that fits stay as they were, a negative one is 0
     * (no guard). */
    _Static_assert((long long)(INT_MAX / 32) * 16 * 2 <= INT_MAX, "stall guard bound overflows int");
    CHECK(envIntClamp(120, 0, INT_MAX / 32) == 120);
    CHECK(envIntClamp(0, 0, INT_MAX / 32) == 0);
    CHECK(envIntClamp(-1, 0, INT_MAX / 32) == 0);
    CHECK(envIntClamp(INT_MAX / 32, 0, INT_MAX / 32) == INT_MAX / 32);
    CHECK(envIntClamp(INT_MAX / 32 + 1, 0, INT_MAX / 32) == INT_MAX / 32);
    CHECK(envIntClamp(134217728, 0, INT_MAX / 32) == INT_MAX / 32);
    CHECK(envIntClamp(INT_MAX, 0, INT_MAX / 32) == INT_MAX / 32);
    CHECK(envIntClamp(LONG_MAX, 0, INT_MAX / 32) == INT_MAX / 32);
    CHECK(envIntClamp(LONG_MIN, 0, INT_MAX / 32) == 0);
#if LONG_MAX > INT_MAX
    CHECK(envIntClamp(4294967297L, 0, INT_MAX / 32) == INT_MAX / 32);
    CHECK(envIntClamp(4294967296L, 0, INT_MAX / 32) == INT_MAX / 32);
#endif

    /* envIntOf: the decimal number it starts with, after white space and one
     * sign; a leading 0 is still decimal (no octal). */
    CHECK(envIntOf("12", 99) == 12);
    CHECK(envIntOf(" 12", 99) == 12);
    CHECK(envIntOf("\t-7", 99) == -7);
    CHECK(envIntOf("+5", 99) == 5);
    CHECK(envIntOf("08", 99) == 8);
    CHECK(envIntOf("0", 99) == 0);
    /* 0x or 0X hex, after an optional sign. */
    CHECK(envIntOf("0x10", 99) == 16);
    CHECK(envIntOf("-0x10", 99) == -16);
    CHECK(envIntOf("0X1f", 99) == 31);
    /* No number: def (unset, empty, blank, not a number, two signs, or a 0x
     * with no hex digit after it). */
    CHECK(envIntOf(NULL, 99) == 99);
    CHECK(envIntOf("", 99) == 99);
    CHECK(envIntOf(" ", 99) == 99);
    CHECK(envIntOf("abc", 99) == 99);
    CHECK(envIntOf("--5", 99) == 99);
    CHECK(envIntOf("+-5", 99) == 99);
    CHECK(envIntOf("0x", 99) == 99);
    CHECK(envIntOf("0xg", 99) == 99);
    CHECK(envIntOf("-", 99) == 99);
    /* Text after the number is ignored. */
    CHECK(envIntOf("12abc", 99) == 12);
    CHECK(envIntOf("0x10z", 99) == 16);
    /* Past a long's range: strtol's saturation, LONG_MAX or LONG_MIN. 20
     * digits are past a 64-bit long (LP64) and a 32-bit one (LLP64) alike. */
    CHECK(envIntOf("99999999999999999999", 99) == LONG_MAX);
    CHECK(envIntOf("-99999999999999999999", 99) == LONG_MIN);

    /* envFlagOf / envFlagOrOf: unset or empty is 0 / def. */
    CHECK(envFlagOf(NULL) == 0);
    CHECK(envFlagOf("") == 0);
    CHECK(envFlagOrOf(NULL, 1) == 1);
    CHECK(envFlagOrOf("", 1) == 1);
    CHECK(envFlagOrOf(NULL, 0) == 0);
    CHECK(envFlagOrOf("", 0) == 0);
    /* The off words, in any case, with white space around them. */
    CHECK(envFlagOf("0") == 0);
    CHECK(envFlagOf(" 0 ") == 0);
    CHECK(envFlagOf("NO") == 0);
    CHECK(envFlagOf("Off") == 0);
    CHECK(envFlagOf("fAlSe") == 0);
    CHECK(envFlagOf("false\n") == 0);
    CHECK(envFlagOrOf("off", 1) == 0);
    /* Anything else is on: not the whole word, more than it, or blank. */
    CHECK(envFlagOf("00") == 1);
    CHECK(envFlagOf("0.0") == 1);
    CHECK(envFlagOf("of") == 1);
    CHECK(envFlagOf("offf") == 1);
    CHECK(envFlagOf("1") == 1);
    CHECK(envFlagOf("yes") == 1);
    CHECK(envFlagOf(" ") == 1);
    CHECK(envFlagOrOf("yes", 0) == 1);

    /* envLevelOf: the number it starts with, else as envFlagOf. */
    CHECK(envLevelOf("2") == 2);
    CHECK(envLevelOf("off") == 0);
    CHECK(envLevelOf("on") == 1);
    CHECK(envLevelOf("") == 0);
    CHECK(envLevelOf(NULL) == 0);

    /* envNumberOf: the decimal fraction it starts with; def when none. */
    CHECK(envNumberOf("1.5", 9.0) == 1.5);
    CHECK(envNumberOf(" 2", 9.0) == 2.0);
    CHECK(envNumberOf("x", 9.0) == 9.0);
    CHECK(envNumberOf(NULL, 9.0) == 9.0);
    CHECK(envNumberOf("", 9.0) == 9.0);

    printf("envparsetest: %d checks passed\n", checks);
    return 0;
}
