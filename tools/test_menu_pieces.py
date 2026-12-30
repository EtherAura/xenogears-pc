#!/usr/bin/env python3
"""Count the pieces the shop titles and Combo list put in each display buffer.

Run the PC menu builders of both engines (src/ and engine/src/), substituting a
counter for the last drawing call. The destination can be in the saved struct or
a separate, larger array; the stored piece counts and both double-buffer slots
are checked too.
"""
from functools import cache
from pathlib import Path
import re
import struct
import subprocess
import tempfile

from pc_link import load_symbols, module_images
from xenofs import Disc, lzss_decompress
from xgrun import ROOT, disc_image

# Keep the source and header paths visible to changed.py, including both forks.
SOURCES = {
    "menu_shop": ("src/menu_shop/sh_801CC720.c", "engine/src/menu_shop/sh_801CC720.c"),
    "menu_gear_shop": ("src/menu_gear_shop/gs_801CDC68.c", "engine/src/menu_gear_shop/gs_801CDC68.c"),
    "battle": ("src/battle/b_8008B478.c", "engine/src/battle/b_8008B478.c"),
}
HEADERS = (("include/menu/shop.h", "include/battle/battle.h"),
           ("engine/include/menu/shop.h", "engine/include/battle/battle.h"))
CC = ["cc", "-std=gnu11", "-w", "-DPLATFORM_PC", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"]

# A different disc's pictures are fitted to the running program. In particular,
# the words next to Circle and Cross can exchange places in the Combo list.
FIT = r"""
#include "port/src/system/gametext_picture.c"
uint8_t* gtImageFile(GtImage* image, int dir, int file, int* size) { abort(); } /* translated images only */
int main(int argc, char** argv) {
    int kind = argc == 2 ? PIC_TEXTURES : PIC_TIMS;
    int sizes[4], size;
    uint8_t* data[4];
    WordRect a[64], b[64];
    if (fread(sizes, sizeof(sizes), 1, stdin) != 1) return 1;
    for (int i = 0; i < 4; i++) {
        data[i] = malloc(sizes[i]);
        if (!data[i] || fread(data[i], sizes[i], 1, stdin) != 1) return 1;
    }
    int na = imageRects(kind, data[1], sizes[1], a, 64);
    int nb = imageRects(kind, data[3], sizes[3], b, 64);
    if (!na || !nb) return 1;
    uint8_t* table = fittedSprites(data[0], sizes[0], data[2], sizes[2], a, na, b, nb,
                                   NULL, data[3], sizes[3], &size);
    return !table || fwrite(table, size, 1, stdout) != 1;
}
"""


@cache
def pictures(region, number, battle):
    directory, file = (0x0C, 3) if battle else (0x10, 1)
    with Disc(disc_image(region, number, ".bin")) as disc:
        bundle = disc.read_file(directory, file, whole_sectors=True)
    members = (1, 2) if battle else (3, 2)
    return tuple(lzss_decompress(bundle[struct.unpack_from("<I", bundle, i * 4)[0]:]) for i in members)


@cache
def module_bytes(region, module):
    extracted = ROOT / "disc" / region / f"{module}.bin"
    if extracted.is_file():
        return extracted.read_bytes()
    disc_yaml = (ROOT / "config" / region / "disc.yaml").read_text()
    match = re.search(rf"\{{name:\s*{re.escape(module)},([^}}]*)\}}", disc_yaml)
    if not match:
        raise RuntimeError(f"missing {module} in config/{region}/disc.yaml")
    body = match.group(1)
    directory = int(re.search(r"\bdir:\s*(0x[0-9A-Fa-f]+|\d+)", body).group(1), 0)
    file = int(re.search(r"\bfile:\s*(0x[0-9A-Fa-f]+|\d+)", body).group(1), 0)
    lzss = bool(re.search(r"\blzss:\s*true\b", body))
    with Disc(disc_image(region, 1, ".bin")) as disc:
        data = disc.read_file(directory, file, whole_sectors=lzss)
    return lzss_decompress(data) if lzss else data


def tables(fit, region, battle):
    for number in (1, 2):
        own = pictures(region, number, battle)
        for source in ("jp", "us"):
            table = own[0]
            if region != source:
                parts = own + pictures(source, number, battle)
                packet = struct.pack("=4i", *map(len, parts)) + b"".join(parts)
                run = subprocess.run([fit, "battle"] if battle else [fit], input=packet,
                                     stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)
                if run.returncode != 0:
                    raise RuntimeError(f"fit {region}<-{source}{number} failed: {run.stderr.decode(errors='replace')}")
                table = run.stdout
            n, = struct.unpack_from("<I", table)
            offsets = struct.unpack_from(f"<{n}H", table, 4)
            yield f"{source}{number}", [struct.unpack_from("<h", table, off)[0] for off in offsets]
    # A .member may alias every glyph to the same maximum-size record.
    validator = (ROOT / "port/src/system/gametext_sprite.c").read_text()
    limit = int(re.search(r"\bMAX_PIECES\s*=\s*(\d+)", validator)[1])
    yield "pack", [limit] * n


BATTLE = r"""
static sBattleVar0 ui;
static sBattleVar1 state;
static sBattleVar0_a230 panel;
sBattleVar0* battleVar0 = &ui;
sBattleVar1* battleVar1 = &state;
BattleBss_800CCB04 D_800CCB04;
s32 comboMenuMoveGlyphX[16], comboMenuMoveGlyphY[16];
void SetPolyG4(void* p) {}
void SetPolyF4(void* p) {}
#define BATTLE_MODULE 1
#define SAVED ui.m1E68_menuGlyphs2
#define SAVED_LEN state.mFC_countOF1E68
s32 battleSetupStringInPolyFT4Large(s32 glyph, POLY_FT4 (*dst)[2], s16 x, s16 y) {
    return count(glyph, dst);
}
static void draw(void) {
    u8 moves[7] = {0}; /* all move slots filled, plus the nine fixed glyphs */
    ui.mA230_menuPanel = &panel;
    for (D_800CCB04.m30_battleOddOrEven = 0; D_800CCB04.m30_battleOddOrEven < 2; D_800CCB04.m30_battleOddOrEven++) {
        setupComboMenuMoveGlyphs(0, moves);
        report("Combo", 16, D_800CCB04.m30_battleOddOrEven == 0);
    }
}
"""
SHOP = r"""
static MenuShop shop;
static MenuContext menu;
MenuContext* gMenuContext = &menu;
s32 shopBuyTitleX[4], shopBuyTitleY[4], shopSellTitleX[2], shopSellTitleY[2];
s32 gearShopTitleX[8], gearShopTitleY[8], gearShopSellTitleX[2], gearShopSellTitleY[2];
#define SAVED shop.m5A0_textPolys
#define SAVED_LEN shop.m46AB_textLength
s32 setupStringInPolyFT4(struct Font* f, s32 glyph, void* dst, s32 odd, s16 x, s16 y, u16 scale) {
    return count(glyph, dst);
}
static void draw(void) {
    menu.m450_shop = &shop;
    for (menu.m308_oddOrEven = 0; menu.m308_oddOrEven < 2; menu.m308_oddOrEven++) {
        int emit = menu.m308_oddOrEven == 0;
#ifdef GEAR
        setupGearShopTitle(0);
        report("Gear-0", 4, emit);
        setupGearShopTitle(1);
        report("Gear-1", 4, emit);
#else
        setupShopBuyTitle();
        report("Buy", 4, emit);
#endif
        setupShopSellTitle();
        report("Sell", 2, emit);
    }
}
"""
COUNTER = r"""
static int calls, needed, capacity, used;
static POLY_FT4 (*base)[2];
#define LENGTH(a) (sizeof(a) / sizeof((a)[0]))
static int count(int glyph, void* dst) {
    if (!calls++) {
        base = dst;
        if (dst == SAVED) capacity = LENGTH(SAVED);
#ifdef EXTRA
        else if (dst == EXTRA) capacity = LENGTH(EXTRA);
#endif
        else abort();
    }
    if (dst != base + used || glyph < 0 || glyph >= (int)LENGTH(pieces) || pieces[glyph] < 0) abort();
    needed += pieces[glyph];
    /* Keep counting after a failure without ever forming a bad pointer. */
    if (needed > capacity) return 0;
    used = needed;
    return pieces[glyph];
}
static void report(const char* title, int expected, int emit) {
    if (calls != expected) abort();
    if (needed <= capacity) {
        int saved_len = (int)SAVED_LEN;
        int extra_len = 0;
        if (saved_len < 0 || saved_len > (int)LENGTH(SAVED)) abort();
#ifdef EXTRA
        extra_len = (int)EXTRA_LEN;
        if (extra_len < 0 || extra_len > (int)LENGTH(EXTRA)) abort();
        if (saved_len != 0 && extra_len != 0) abort();
#endif
        int drawn = saved_len + extra_len;
        int want = needed;
#ifndef BATTLE_MODULE
        if (want > 255 && sizeof(SAVED_LEN) == 1) {
#ifdef EXTRA
            if (sizeof(EXTRA_LEN) == 1) want = 255;
#else
            want = 255;
#endif
        }
#endif
        if (drawn != want) abort();
    }
    if (emit) printf("%s %d %d\n", title, needed, capacity);
    calls = needed = used = 0;
}
int main(void) {
    if (!fread(pieces, sizeof(pieces), 1, stdin)) return 1;
    draw();
    return 0;
}
"""


def probe(exe, region, engine, module, symbols, images):
    battle = module == "battle"
    path = SOURCES[module][engine]
    include = Path(HEADERS[engine][battle]).parents[1]
    flags = [*CC, f"-I{include}", f"-DVERSION_JP={int(region == 'jp')}", f"-DVERSION_US={int(region == 'us')}"]
    # Probe the declarations after preprocessing. Older builds have only SAVED.
    unit = subprocess.check_output([*flags, "-E", path], cwd=ROOT, text=True)
    extra = "pcBattleMenuGlyphs2" if battle else "pcShopTextPolys"
    extra_len = "pcBattleMenuGlyphs2Count" if battle else "pcShopTextLength"
    has_extra = bool(re.search(rf"\b{extra}\s*\[", unit) and re.search(rf"\b{extra_len}\b", unit))
    if has_extra:
        flags.extend([f"-DEXTRA={extra}", f"-DEXTRA_LEN={extra_len}"])
    if module == "menu_gear_shop":
        flags.append("-DGEAR")
    harness = f'#include <stdio.h>\n#include <stdlib.h>\n#include "{path}"\n'
    image = module_bytes(region, module)
    for name, length in {"menu_shop": [("shopBuyTitleGlyphs", 4), ("shopSellTitleGlyphs", 2)],
                         "menu_gear_shop": [("gearShopTitleGlyphs", 8), ("gearShopSellTitleGlyphs", 2)],
                         "battle": [("comboMenuMoveGlyphs", 16)]}[module]:
        start = symbols[name][1] - images[module][0]
        ids = struct.unpack_from(f"{length}B", image, start)
        harness += f'u8 {name}[{length}] = {{{",".join(map(str, ids))}}};\n'
    harness += "static int pieces[4096];\nstatic int count(int, void*);\nstatic void report(const char*, int, int);\n"
    harness += BATTLE if battle else SHOP
    harness += COUNTER
    subprocess.run([*flags, "-fsanitize=bounds", "-fno-sanitize-recover=bounds", "-x", "c", "-", "-o", exe],
                   input=harness, text=True, cwd=ROOT, check=True)
    return has_extra


def main():
    for region in ("jp", "us"):
        for number in (1, 2):
            if not disc_image(region, number, ".bin").is_file():
                print(f"menu-pieces: skipped: missing {region} disc {number}")
                return 0
    rows = []
    failures = known = checks = 0
    with tempfile.TemporaryDirectory() as tmp:
        fit, exe = Path(tmp) / "fit", Path(tmp) / "probe"
        sdl = subprocess.check_output(["pkg-config", "--cflags", "sdl3"], text=True).split()
        subprocess.run([*CC, "-Iinclude", "-Iport/src", *sdl, "port/src/system/gametext_sprite.c",
                        "-x", "c", "-", "-o", fit], input=FIT, text=True, cwd=ROOT, check=True)
        for region in ("jp", "us"):
            symbols, images = load_symbols(region), module_images(region)
            inputs = {b: list(tables(fit, region, b)) for b in (False, True)}
            for engine, label in enumerate(("Original", "Enhanced")):
                for module in SOURCES:
                    has_extra = probe(exe, region, engine, module, symbols, images)
                    for source, pieces in inputs[module == "battle"]:
                        data = struct.pack("=4096i", *pieces, *([-1] * (4096 - len(pieces))))
                        run = subprocess.run([exe], input=data, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                             check=False)
                        if run.returncode != 0:
                            checks += 1
                            failures += 1
                            err = run.stderr.decode(errors="replace").strip().splitlines()
                            detail = err[-1] if err else f"exit {run.returncode}"
                            print(f"FAIL {region} {label} {module} * {source}: {detail}")
                            continue
                        for line in run.stdout.decode().splitlines():
                            title, needed, capacity = line.split()
                            rows.append((region, label, module, title, source, int(needed), int(capacity), has_extra))

    # The original US layout alone still has the two small arrays; once any US
    # engine or module moves off retail sizes, any remaining US overrun fails.
    us_rows = [r for r in rows if r[0] == "us"]
    us_untouched_retail = bool(us_rows) and all(
        not has_extra and capacity == (30 if module == "battle" else 22)
        for _, _, module, _, _, _, capacity, has_extra in us_rows
    )
    for region, label, module, title, source, needed, capacity, _ in rows:
        checks += 1
        status = "ok"
        if needed > capacity:
            if region == "us" and source == "pack" and us_untouched_retail:
                status = "known"
                known += 1
            else:
                status = "FAIL"
                failures += 1
        print(f"{status} {region} {label} {module} {title} {source}: {needed}/{capacity}")
    print(f"menu pieces: {checks} cases, {known} known US pack overruns, {failures} failures")
    return bool(failures)


if __name__ == "__main__":
    raise SystemExit(main())
