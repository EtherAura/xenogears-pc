/*
 * The battle's HUD in the wide picture: the party's boxes and the rest of
 * the HUD anchored to the wide picture's edges, as src/battle/b_800728B8.c
 * draws them on the PC, moved out of that matched file.
 */
#include "common.h"
#include "psyq.h"
#include "main/dialog.h"
#include "battle/battle.h"
#include "pc_arena.h"
#include "pc_game.h"

extern u8 currentBattleMode;

/*
 * The wide picture (include/pc_wide.h): the party's status boxes spread to
 * its edges, the first at the left edge and the last at the right (one box
 * stays in the middle). Only the wide picture moves; the 4:3 one is as on
 * the PS1. The example of anchoring 2D to the wide edges.
 */
s32 pcBattleWidePartyBoxDx(s32 i) {
    s32 n = 0;
    s32 k;

    for (k = 0; k < 3; k++) {
        n += battleVisualEntities[k].m2_characterId != 0x7F;
    }
    return n > 1 ? (2 * i - (n - 1)) * pcWideView / (n - 1) : 0;
}

static void widePolyArray(POLY_FT4* p, s32 count, s32 oddOrEven, s32 dx) {
    s32 i;

    for (i = 0; i < count; i++) {
        pcWidePrim(&p[i * 2 + oddOrEven], dx, 0);
    }
}

void pcBattleWideAnchorPartyBoxes(void) {
    s32 i, dx;

    for (i = 0; i < 3; i++) {
        dx = pcBattleWidePartyBoxDx(i);
        widePolyArray(battleVar0->m2E08_timeBars[i][0], battleVar1->m74_timeBarsLengths[i],
                      battleVar1->m84_timeBarsOddOrEven[i], dx);
        widePolyArray(battleVar0->m835C_apFuelLabels[i].m0_apLabel[0], battleVar0->m835C_apFuelLabels[i].m1E2_apLabelLength,
                      battleVar0->m835C_apFuelLabels[i].m1E0_oddOrEven, dx);
        widePolyArray(battleVar0->m835C_apFuelLabels[i].mA0_fuelLabel[0],
                      battleVar0->m835C_apFuelLabels[i].m1E3_fuelLabelLength,
                      battleVar0->m835C_apFuelLabels[i].m1E0_oddOrEven, dx);
        widePolyArray(battleVar0->m6008_apFuelDigits[i][0], battleVar1->mEC_apFuelDigitCounts[i],
                      battleVar1->m99_oddOrEven[i], dx);
        widePolyArray(battleVar0->m3A88_hpDigits[i][0], battleVar1->mE0_hpDigitCounts[i], battleVar1->m93_oddOrEven[i],
                      dx);
        widePolyArray(battleVar0->m818_portraits[i], 1, battleVar1->m83_portraitsOddOrEven, dx);
        widePolyArray(battleVar0->m0_apBarFrame[i][0], battleVar1->m78_apBarFrameLengths[i],
                      battleVar1->mA2_apBarFrameOddOrEven, dx);
        pcWidePrim(&battleVar0->m740_APOrFuelPoly[0][i * 2 + D_800CCB04.m30_battleOddOrEven], dx, 0);
        pcWidePrim(&battleVar0->m5A0_timeBarFills[0][i * 2 + battleVar1->m84_timeBarsOddOrEven[i]], dx, 0);
    }
}

/*
 * The rest of the wide HUD (pcBattleWideAnchorPartyBoxes above has the party's
 * boxes): what sits at the 4:3 picture's left goes to the wide picture's
 * left edge, what sits at its right to the right edge, and the middle stays.
 *   - left: the turn gauge and its "Time" label (which flies there from its
 *     owner's box: it follows that box, then the edge), the AP marks and
 *     counter, the deathblow input list, the command ring, and the target's
 *     name window under the first box;
 *   - the gear cockpit (battleDrawOverallUI): its left and right panels go to
 *     the edges, its top and bottom bands open up from the middle and the gap
 *     is filled with copies of their middle piece; the scope and its marker
 *     stay round the target;
 *   - menus, dialogs and the enemies' attack names stay in the middle; the
 *     target cursor and damage numbers follow the actors.
 * Only the wide picture moves (include/pc_wide.h); the 4:3 one is the PS1's.
 */
static void wideHudArray(POLY_FT4* p, s32 count, s32 oddOrEven, s32 dx) {
    s32 i;

    for (i = 0; dx != 0 && i < count; i++) {
        pcWidePrim(&p[i * 2 + oddOrEven], dx, 0);
    }
}

static s32 wideMinX(POLY_FT4* p) {
    s32 a = p->x0 < p->x1 ? p->x0 : p->x1;
    s32 b = p->x2 < p->x3 ? p->x2 : p->x3;

    return a < b ? a : b;
}

static s32 wideMaxX(POLY_FT4* p) {
    s32 a = p->x0 > p->x1 ? p->x0 : p->x1;
    s32 b = p->x2 > p->x3 ? p->x2 : p->x3;

    return a > b ? a : b;
}

/* A cockpit piece by where it is: a left or right panel, else the middle. */
static void wideHudSides(POLY_FT4* p, s32 count, s32 oddOrEven) {
    s32 i;

    for (i = 0; i < count; i++) {
        POLY_FT4* q = &p[i * 2 + oddOrEven];
        if (wideMaxX(q) <= 0x80) {
            pcWidePrim(q, -pcWideView, 0);
        } else if (wideMinX(q) >= 0xC0) {
            pcWidePrim(q, pcWideView, 0);
        }
    }
}

/* A piece of a band across the top or the bottom (y above or below band). */
static s32 wideInBand(POLY_FT4* q, s32 band) {
    s32 y = q->y0 < q->y3 ? q->y0 : q->y3;
    s32 y1 = q->y0 > q->y3 ? q->y0 : q->y3;

    return band == 0 ? y1 <= 0x20 : y >= 0xB8;
}

/* The cockpit's top and bottom bands: each half moves out to its edge, and
 * copies of the left half's innermost piece (16 pixels: the band repeats)
 * fill the middle, drawn only in the wide picture. Pieces off the bands go by
 * wideHudSides. */
static void wideHudBands(POLY_FT4* p, s32 count, s32 oddOrEven) {
    s32 i, band, x, w, l1, r0;
    POLY_FT4* fill;
    POLY_FT4* c;

    for (i = 0; i < count; i++) {
        POLY_FT4* q = &p[i * 2 + oddOrEven];
        if (!wideInBand(q, 0) && !wideInBand(q, 1)) {
            /* The status panel's pieces (top right); a lone mark below it
             * belongs to the scope. */
            if (q->y0 < 0x78 || wideMaxX(q) <= 0x80) {
                wideHudSides(q, 1, 0);
            }
        } else {
            pcWidePrim(q, wideMinX(q) + wideMaxX(q) < 0x140 ? -pcWideView : pcWideView, 0);
        }
    }
    for (band = 0; band < 2; band++) {
        fill = NULL;
        l1 = -0x1000;
        r0 = 0x1000;
        for (i = 0; i < count; i++) {
            POLY_FT4* q = &p[i * 2 + oddOrEven];
            if (!wideInBand(q, band)) {
                continue;
            }
            if (wideMinX(q) + wideMaxX(q) < 0x140) {
                if (wideMaxX(q) > l1) {
                    l1 = wideMaxX(q);
                    fill = q;
                }
            } else if (wideMinX(q) < r0) {
                r0 = wideMinX(q);
            }
        }
        /* Only a plain piece: 16 pixels of 16 texels, not mirrored. */
        if (!pcWideShifts() || fill == NULL || r0 == 0x1000 || fill->x1 - fill->x0 != 16 || fill->x3 - fill->x2 != 16 ||
            fill->u1 - fill->u0 != 16) {
            continue;
        }
        for (x = l1 - pcWideView; x < r0 + pcWideView; x += 16) {
            w = r0 + pcWideView - x < 16 ? r0 + pcWideView - x : 16;
            c = pcWideAlloc(sizeof(POLY_FT4));
            if (c == NULL) {
                return;
            }
            *c = *fill;
            c->x0 = c->x2 = x;
            c->x1 = c->x3 = x + w;
            c->u1 = c->u0 + w;
            c->u3 = c->u2 + w;
            pcTextureHudPrim(D_800CCB04.m0_pCurrentBattleOT + 1, c); /* the file's AddPrim (b_800728B8.c) */
            pcWideOnly(c);
        }
    }
}

static void wideHudCockpit(void) {
    sBattleRenderStruct2* r = pBattleRenderStruct2;

    if (battleVar1->mC7_drawGearFuel) {
        wideHudSides(r->m3E80_modeLabel, r->m5D70_count[7], r->m5D83_oddOrEven[3]);
        wideHudSides(r->m5280_fuelDigits, r->m5D70_count[0xC], r->m5D83_oddOrEven[8]);
        wideHudSides(r->m53C0_maxFuelDigits, r->m5D70_count[0xD], r->m5D83_oddOrEven[9]);
        wideHudSides(r->m43D0_modeLabelShadow, r->m5D70_count[0xF], r->m5D83_oddOrEven[0xB]);
    }
    if (battleVar1->mAD_drawGearHud) {
        /* Linked first, so drawn under the rest (as the bands are). */
        wideHudBands(r->m2530_frameShadow, r->m5D70_count[0xE], r->m5D83_oddOrEven[0xA]);
        wideHudBands(r->m3C0_markerXFrame, r->m5D70_count[1], r->m5D83_oddOrEven[0x10]);
        wideHudSides(r->m0, r->m5D70_count[0], r->m5D83_oddOrEven[0xF]);
        wideHudSides(r->m1720_frame, r->m5D70_count[4], r->m5D83_oddOrEven[0]);
        if (r->m5DA2_blinkTimer < 15) {
            wideHudSides(r->m4CE0_statusGlyphs, r->m5DA1_count, r->m5DA0_oddOrEven);
        }
        wideHudSides(r->m3AC0_boosterLabel, r->m5D70_count[5], r->m5D83_oddOrEven[1]);
        wideHudSides(r->m3E30, r->m5D70_count[6], r->m5D83_oddOrEven[2]);
        wideHudSides(r->m4E70_attackDigits, r->m5D70_count[8], r->m5D83_oddOrEven[4]);
        wideHudSides(r->m4FB0_infinityChanceDigits, r->m5D70_count[9], r->m5D83_oddOrEven[5]);
        wideHudSides(r->m50A0_defenceDownDigits, r->m5D70_count[0xA], r->m5D83_oddOrEven[6]);
        wideHudSides(r->m51E0_agilityDigits, r->m5D70_count[0xB], r->m5D83_oddOrEven[7]);
    }
}

/* The "Time" label's dx: at the gauge, the left edge; flying there from a
 * box, from that box's dx to the edge as it goes. */
static s32 wideTimeLabelDx(void) {
    s32 i, total, t, from;

    for (i = 0; i < 3; i++) {
        if (battleVisualEntities[i].m2_characterId != 0x7F &&
            (battleVar1->m90_perPCTimeBarStatus[i] == 2 || battleVar1->m90_perPCTimeBarStatus[i] == 3)) {
            from = pcBattleWidePartyBoxDx(i);
            total = battleVar1->m4C_timeBarAnimationTargetPositionY - (battleVar1->m44_timeBarScreenPositionY + 5);
            t = total > 0 ? (battleVar1->m6C_timeBarAnimationY >> 8) : 0;
            t = t > total ? total : t < 0 ? 0 : t;
            return total > 0 ? from + (-pcWideView - from) * t / total : from;
        }
    }
    return -pcWideView;
}

void pcBattleWideHud(void) {
    s32 i, left = -pcWideView;
    sBattleDialogWindow* w;

    if (pcWideView == 0) {
        return;
    }
    if (currentBattleMode == 1) {
        pcVersusViewSwap(1); /* the turn gauge is the bar's: player 2's when its bar is shown (mirror.c) */
        wideHudArray(battleVar0->m2E08_timeBars[3][0], battleVar1->m74_timeBarsLengths[3],
                     battleVar1->m84_timeBarsOddOrEven[3], wideTimeLabelDx());
        pcWidePrim(&battleVar0->m5A0_timeBarFills[0][6 + battleVar1->m84_timeBarsOddOrEven[3]], left, 0);
        for (i = 0; i < battleVar1->m97_apMarkCount; i++) {
            pcWidePrim(&battleVar0->m908_apMarks[battleVar1->m98_apMarksOddOrEven + i * 2], left, 0);
        }
        pcVersusViewSwap(0);
        wideHudArray(battleVar0->m9C8_APCounterDisplayPolys[0], battleVar1->m7B_apCounterLength,
                     battleVar1->mA4_oddOrEven7B, left);
        if (!pcVersusEnemyRing()) {
            for (i = 0; i < 2; i++) {
                wideHudArray(battleVar0->m641C_commandGlyphs[i], battleVar1->mD0_battleCommandLength[i],
                             battleVar1->mA3_641COddOrEven, left);
            }
        }
        if (battleVar1->mA8_drawComboInput) {
            wideHudArray(pBattleRenderStruct2->m5550_commandNames, pBattleRenderStruct2->m5D70_count[0x10],
                         pBattleRenderStruct2->m5D83_oddOrEven[0xC], left);
            wideHudArray(pBattleRenderStruct2->m5640_comboInputIcons, pBattleRenderStruct2->m5D70_count[0x11],
                         pBattleRenderStruct2->m5D83_oddOrEven[0xD], left);
            wideHudArray(pBattleRenderStruct2->m5C80_fuelCosts, pBattleRenderStruct2->m5D70_count[0x12],
                         pBattleRenderStruct2->m5D83_oddOrEven[0xE], left);
        }
    }
    /* The target's name, in its window under the first box. */
    if (previousEntityTurn.m8_nameLabels[0].m5D_monsterNameIsDisplayed) {
        pcWidePrim(&previousEntityTurn.m8_nameLabels[0].m0_polys[D_800CCB04.m30_battleOddOrEven], left, 0);
    }
    if (battleVar1->mB0_isDialogWindowInitialized[5] && battleDialogWindows[5] != NULL) {
        w = battleDialogWindows[5];
        wideHudArray(w->m0_corners[0], w->m5A0_cornerCount, w->m5A4_oddOrEven, left);
        for (i = 0; i < 2; i++) {
            pcWidePrim(&w->m280_leftEdge[i][w->m5A4_oddOrEven], left, 0);
            pcWidePrim(&w->m320_rightEdge[i][w->m5A4_oddOrEven], left, 0);
            pcWidePrim(&w->m140_topEdge[i][w->m5A4_oddOrEven], left, 0);
            pcWidePrim(&w->m1E0_bottomEdge[i][w->m5A4_oddOrEven], left, 0);
        }
        pcWidePrim(&w->m3C0_polyG4[w->m5A4_oddOrEven], left, 0);
    }
    wideHudCockpit();
}
