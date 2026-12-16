#ifndef BATTLE_PC_GEAR_COST_H
#define BATTLE_PC_GEAR_COST_H

/*
 * The fuel cost digits of one row of the Gear special-device list
 * (setupGearSpecialMenu). The game draws four digits from the ten digit
 * glyphs, blanking leading zeros; a cost of 10000 or more made the first
 * digit 10 or more and read past those glyphs. Slot 0 (Frame HP) handles
 * that itself; the other rows keep the four low digits.
 */

#ifdef PLATFORM_PC
#include "common.h"

#define PC_GEAR_COST_BLANK (-1)

/* glyph[0]: the leading fifth digit (slot 0 widened only), glyph[1..4]: the
 * four digits; a digit glyph index 0-9, or PC_GEAR_COST_BLANK. used: the row
 * holds a command (its last digit is drawn). wide: slot 0 draws its fifth
 * digit. Returns what the game's loop leaves in the cost (its last digit). */
static inline u16 pcGearCostGlyphs(u16 cost, int row, int used, int wide, s8 glyph[5]) {
    static const u16 div[3] = {1000, 100, 10};
    int started = 0;
    int j;
    u8 d;

    glyph[0] = PC_GEAR_COST_BLANK;
    /* Slot 0 only when it holds Frame HP, as before; rows 1-3 always, so no
     * digit reaches 10. Every digit after the cut is drawn, zeros too. */
    if (cost >= 10000 && (row != 0 || used)) {
        if (row == 0 && wide) {
            glyph[0] = (s8)(cost / 10000);
        }
        started = 1;
        cost %= 10000;
    }
    for (j = 0; j < 3; j++) {
        d = cost / div[j];
        if (d != 0 || started) {
            glyph[j + 1] = (s8)d;
            started = 1;
            cost -= d * div[j];
        } else {
            glyph[j + 1] = PC_GEAR_COST_BLANK;
        }
    }
    glyph[4] = used ? (s8)(cost % 10) : PC_GEAR_COST_BLANK;
    return cost;
}
#endif

#endif
