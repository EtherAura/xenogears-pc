#!/usr/bin/env python3
"""Check battle loader bounds under ASan and UBSan across both engines and regions.

Compiles src/battle_loader/bld_801E4048.c and engine/src/battle_loader/bld_801E4048.c
for US and JP with -fsanitize=address,bounds and runs:
  - hud:   batteLoaderPhase3_0_sub0() and batteLoaderPhase3_0_sub1() (8 time fills,
           6 AP/fuel polys, untouched portraits, and in-bounds apBarFrame indexing);
  - sixth: batteLoaderPhase1_1() and batteLoaderPhase2_2() with 8 enemies on foot
           and in Gears (no read past currentBattleConfig; entity 8 matches retail's
           0x80 until phase 2 overwrites every entity's facing).
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

from xgrun import ROOT

SOURCES = (
    ("Original", "src/battle_loader/bld_801E4048.c", "include"),
    ("Enhanced", "engine/src/battle_loader/bld_801E4048.c", "engine/include"),
)
# Keep headers visible to changed.py for both forks.
HEADERS = (
    "include/battle/battle.h",
    "include/battle_loader/battle_loader.h",
    "engine/include/battle/battle.h",
    "engine/include/battle_loader/battle_loader.h",
)
CC = [
    "cc", "-std=gnu11", "-O1", "-g", "-w", "-DPLATFORM_PC",
    "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
    "-fsanitize=address,bounds", "-fno-sanitize-recover=all", "-fno-omit-frame-pointer",
]

HARNESS = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static sBattleVar0 var0;
static sBattleVar1 var1;
static sBattleVar2 var2;
static sBattleMechaInitData mechaInit;
sBattleVar0* battleVar0 = &var0;
sBattleVar1* battleVar1 = &var1;
sBattleVar2* battleVar2 = &var2;
sBattleMechaInitData* battleMechaInitData = &mechaInit;
sBattleMechaInitData* battleLoadDataVar2 = &mechaInit;
sBattleConfig currentBattleConfig;
BattleBss_800C3EB0 battleBssBlock;
sBattleVisualEntity battleVisualEntities[11];
BattleBss_800D2DCC isBattleSlotFilled;
BattleBss_800CCCE8 battleEntities;
sApStruct apConfigArray[11];
GameState gameState;
u8 battleCharacters[4];
u8 battlePartyLayoutType;
u8 battleMonsterMapping[11];
u8 battleSlotLayout[32][4];
u8 needBattleEventOverlay;
u8* battleCommandsSetups[19];
u16 party1C_InitialValues[16];
u8* battleFont;
u16 partyMemberSpritesOffset[9];
s32 battleOddOrEven;

void pcVersusRosterSpaceTeams(void) {}
void pcGauntletSpaceGears(void) {}
int pcArenaRosterEnemyTeams(void) { return 0; }
int pcArenaRosterMixed(void) { return 0; }
int pcArenaRosterSide(int entity) { return entity >= 3; }

u16 characterIdToTargetBitmask(u8 a) { return (u16)(1u << a); }
u16 GetTPage(s32 tp, s32 abr, s32 x, s32 y) { return (u16)getTPage(tp, abr, x, y); }
u16 GetClut(s32 x, s32 y) { return (u16)(((y & 0x1FF) << 6) | ((x >> 4) & 0x3F)); }
void SetShadeTex(void* p, s32 tge) {
    if (tge) ((P_TAG*)p)->code |= 1;
    else ((P_TAG*)p)->code &= (u8)~1;
}
void SetPolyG4(void* p) { setlen(p, 8); setcode(p, 0x38); }
void SetPolyGT4(void* p) { setlen(p, 12); setcode(p, 0x3C); }
void SetLineF2(void* p) { setlen(p, 3); setcode(p, 0x40); }

void computeMenuBorder(void* font, s32 glyphIndex, s32* polyCount, s32* colorDepth,
                       s32* clutX, s32* clutY, s32* tpX, s32* tpY) {
    (void)font; (void)glyphIndex;
    *polyCount = 1; *colorDepth = 0;
    *clutX = 16; *clutY = 496; *tpX = 640; *tpY = 256;
}

static int textPolyCalls;
static POLY_FT4* textPolySeen[16];
static int portraitCalls;
static int labelCalls;

s32 battleSetupStringInPolyFT4Small(s32 character, POLY_FT4* polys, s16 x, s16 y) {
    (void)polys; (void)x; (void)y;
    if (character == 0x52) return 2;
    if (character == 0x53) return 3;
    abort();
}

s32 battleSetupStringInPolyFT4Large(s32 character, POLY_FT4* polys, s16 x, s16 y) {
    (void)polys; (void)x; (void)y;
    if (character >= 0x61 && character <= 0x63) { portraitCalls++; return 1; }
    if (character == 0x90 || character == 0x91) { labelCalls++; return 2; }
    abort();
}

void battleSetupTextPoly(POLY_FT4* p) {
    if (textPolyCalls >= 16) abort();
    textPolySeen[textPolyCalls++] = p;
}

s8 getEntityToFace(u8 entity) {
    return entity < 3 ? 3 : 0;
}

s32 getDirectionBetween2BattleEntities(u8 a, u8 b) {
    return battleVisualEntities[a].mA_X > battleVisualEntities[b].mA_X;
}

static int check_hud(void) {
    for (int odd = 0; odd < 2; odd++) {
        memset(&var0, 0, sizeof(var0));
        memset(&var1, 0, sizeof(var1));
        memset(battleVisualEntities, 0, sizeof(battleVisualEntities));
        memset(var0.m818_portraits, 0xA5, sizeof(var0.m818_portraits));
        battleOddOrEven = odd;
        battlePartyLayoutType = 2;

        batteLoaderPhase3_0_sub0();

        for (int r = 0; r < 4; r++) {
            for (int b = 0; b < 2; b++) {
                POLY_GT4* p = &var0.m5A0_timeBarFills[r][b];
                if (p->code != 0x3C || p->r0 != 0x80 || p->g0 != 0x80 || p->b0 != 0x80 ||
                    p->r1 != 0x80 || p->g1 != 0x80 || p->b1 != 0x80 ||
                    p->r2 != 0 || p->g2 != 0 || p->b2 != 0 ||
                    p->r3 != 0 || p->g3 != 0 || p->b3 != 0 ||
                    p->tpage != GetTPage(0, 0, 640, 256)) {
                    fprintf(stderr, "timeBarFill[%d][%d] not initialized\n", r, b);
                    return 1;
                }
            }
        }
        for (int r = 0; r < 3; r++) {
            for (int b = 0; b < 2; b++) {
                POLY_G4* p = &var0.m740_APOrFuelPoly[r][b];
                if (p->code != 0x38 || p->r2 != 0x4F || p->g2 != 0x4F || p->b2 != 0x4F ||
                    p->r3 != 0x4F || p->g3 != 0x4F || p->b3 != 0x4F) {
                    fprintf(stderr, "APOrFuelPoly[%d][%d] not initialized\n", r, b);
                    return 1;
                }
            }
        }
        for (int k = 0; k < 12; k++) {
            if (var0.m908_apMarks[k].code != 0x40 ||
                var0.m908_apMarks[k].r0 != 0xFF || var0.m908_apMarks[k].g0 != 0xFF || var0.m908_apMarks[k].b0 != 0xFF) {
                fprintf(stderr, "apMarks[%d] not initialized\n", k);
                return 1;
            }
        }
        const unsigned char* bytes = (const unsigned char*)var0.m818_portraits;
        for (size_t k = 0; k < sizeof(var0.m818_portraits); k++) {
            if (bytes[k] != 0xA5) {
                fprintf(stderr, "m818_portraits overwritten at byte %zu (got 0x%02x)\n", k, bytes[k]);
                return 1;
            }
        }

        for (int i = 0; i < 3; i++) battleVisualEntities[i].m2_characterId = (u8)i;
        textPolyCalls = portraitCalls = labelCalls = 0;
        batteLoaderPhase3_0_sub1();
        if (textPolyCalls != 9 || portraitCalls != 3 || labelCalls != 6) {
            fprintf(stderr, "unexpected sub1 calls: text=%d portrait=%d label=%d\n",
                    textPolyCalls, portraitCalls, labelCalls);
            return 1;
        }
        int idx = 0;
        for (int i = 0; i < 3; i++) {
            for (int piece = 2; piece < 5; piece++) {
                if (textPolySeen[idx++] != &var0.m0_apBarFrame[i][piece][odd]) {
                    fprintf(stderr, "wrong apBarFrame pointer for party %d piece %d odd %d\n", i, piece, odd);
                    return 1;
                }
            }
        }
    }
    return 0;
}

static int check_sixth(void) {
    static u8 cmds[8];
    for (int k = 0; k < 19; k++) battleCommandsSetups[k] = cmds;

    for (int gear = 0; gear < 2; gear++) {
        memset(&currentBattleConfig, 0, sizeof(currentBattleConfig));
        memset(&battleEntities, 0, sizeof(battleEntities));
        memset(&battleBssBlock, 0, sizeof(battleBssBlock));
        memset(battleVisualEntities, 0, sizeof(battleVisualEntities));
        memset(&isBattleSlotFilled, 0, sizeof(isBattleSlotFilled));
        memset(&mechaInit, 0, sizeof(mechaInit));
        memset(&gameState, 0, sizeof(gameState));
        memset(&var2, 0, sizeof(var2));

        battleCharacters[0] = 0;
        battleCharacters[1] = battleCharacters[2] = 0x7F;
        battleVisualEntities[0].m2_characterId = 0;
        battleVisualEntities[1].m2_characterId = battleVisualEntities[2].m2_characterId = 0x7F;
        currentBattleConfig.m4_entityIds[0] = 0;
        mechaInit.m4_slotPositions[0].m0_party[0].vx = 100;
        for (int s = 0; s < 7; s++) {
            for (int p = 0; p < 3; p++) mechaInit.m4_slotPositions[s].mC_monsters[p].vx = 200;
        }
        for (int s = 0; s < 8; s++) {
            int slot = s % 7;
            mechaInit.m100_gearPositions[slot][1].vx = 200;
            currentBattleConfig.m4_entityIds[s + 4] = (u8)(s | (gear ? 0x80 : 0));
            /* Alternating bit 0x80 so off-by-3 vs direct indexing is unambiguous. */
            currentBattleConfig.m18_monsterPositions[s] = (u8)(slot | ((s & 1) ? 0x80 : 0));
        }

        batteLoaderPhase1_1();

        for (int i = 3; i < 8; i++) {
            u8 expected = (u8)(currentBattleConfig.m18_monsterPositions[i] & 0x80);
            if (battleVisualEntities[i].m6_direction != expected) {
                fprintf(stderr, "gear=%d entity %d m6_direction=%u want %u\n",
                        gear, i, battleVisualEntities[i].m6_direction, expected);
                return 1;
            }
        }
        /* Retail entity 8..10 read spuAllocatedBlocks[0] (0x81, 5, next < 12). */
        if (battleVisualEntities[8].m6_direction != 0x80 ||
            battleVisualEntities[9].m6_direction != 0 ||
            battleVisualEntities[10].m6_direction != 0) {
            fprintf(stderr, "gear=%d entities 8..10 directions = %u,%u,%u want 128,0,0\n",
                    gear, battleVisualEntities[8].m6_direction,
                    battleVisualEntities[9].m6_direction, battleVisualEntities[10].m6_direction);
            return 1;
        }

        batteLoaderPhase2_2();
        for (int i = 3; i < 11; i++) {
            if (battleVisualEntities[i].m6_direction != 1) {
                fprintf(stderr, "gear=%d after phase2_2 entity %d m6_direction=%u want 1\n",
                        gear, i, battleVisualEntities[i].m6_direction);
                return 1;
            }
        }
    }
    return 0;
}

int main(int argc, char** argv) {
    const char* mode = argc > 1 ? argv[1] : "all";
    if (!strcmp(mode, "hud")) return check_hud();
    if (!strcmp(mode, "sixth")) return check_sixth();
    return check_hud() || check_sixth();
}
"""


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--only", choices=("hud", "sixth"), help="run only one check")
    args = ap.parse_args()
    modes = (args.only,) if args.only else ("hud", "sixth")

    env = dict(os.environ)
    env["ASAN_OPTIONS"] = "detect_leaks=0:halt_on_error=1"
    env["UBSAN_OPTIONS"] = "print_stacktrace=1:halt_on_error=1"

    failures = checks = 0
    with tempfile.TemporaryDirectory(prefix="bld-bounds-") as tmp:
        for engine, src, inc in SOURCES:
            for region in ("us", "jp"):
                exe = Path(tmp) / f"probe-{engine}-{region}"
                code = f'#include "{src}"\n' + HARNESS
                flags = [
                    *CC, f"-I{inc}",
                    f"-DVERSION_JP={int(region == 'jp')}",
                    f"-DVERSION_US={int(region == 'us')}",
                    "-x", "c", "-", "-o", str(exe),
                ]
                subprocess.run(flags, input=code, text=True, cwd=ROOT, check=True)
                for mode in modes:
                    checks += 1
                    run = subprocess.run([str(exe), mode], env=env, capture_output=True, text=True, check=False)
                    if run.returncode == 0:
                        print(f"ok {region} {engine} {mode}")
                    else:
                        failures += 1
                        lines = (run.stderr + run.stdout).strip().splitlines()
                        detail = next((l for l in lines if "runtime error:" in l or "ERROR: AddressSanitizer:" in l),
                                      lines[0] if lines else f"exit {run.returncode}")
                        print(f"FAIL {region} {engine} {mode}: {detail}")
    print(f"battle loader bounds: {checks} checks, {failures} failures")
    return bool(failures)


if __name__ == "__main__":
    raise SystemExit(main())
