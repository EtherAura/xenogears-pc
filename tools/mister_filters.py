#!/usr/bin/env python3
"""The port's recommended CRT setups as MiSTer FPGA video filters and shadow masks.

    python tools/mister_filters.py             # write the files of the 27 looks
    python tools/mister_filters.py --check     # compare them with the table, write nothing
    python tools/mister_filters.py --preset "My look.slangp" --folder OUT    # a saved preset's, from its exported file

The nine setups, each in Sharp, Standard and Soft, are the shaders[] table in port/src/ui/shaders.cpp, read by
tools/shader_presets.py. A look gets a horizontal filter, a vertical filter and, where the table names a mask, a shadow
mask. They come near a look and do not reproduce it: a filter is four weights and a mask a small tile, for any picture.

A filter is 16 rows, one for each sixteenth of the way from a pixel to the next, of four weights in 128ths: for the
pixel before, the pixel, the next and the one after. A mask is "v2", "width,height" and rows of cells, three hexadecimal
digits each: the lit channels (red 4, green 2, blue 1), their gain (1 + n/16) and the level of the others (n/16).

A saved preset is a file of the menu's Export slang preset, made from one of the nine setups. Its filters go into another
folder than the port's own and have the file's name, letters outside ASCII too; the text in them is ASCII, so the name in
their first line has "?" for such a letter.

A table or a saved preset that does not read as expected, a setup without a mapping or a value it needs that is not there
stops every form before a file is written.
"""

from __future__ import annotations

import argparse
import re
import sys
from collections.abc import Callable
from itertools import zip_longest
from math import exp, hypot, isfinite, log, nan, pi, sin, sqrt
from pathlib import Path
from typing import NamedTuple

import shader_presets
from shader_presets import TABLE, VARIANTS, TableError

FOLDER = shader_presets.FOLDER.parent / "mister"
PAGES = {"README.md", "README.ja.md"}  # (written by hand)

VALUE = re.compile(r'^(\w+) = "([^"]+)"$', re.M)  # a value in the text of a slang preset

# A saved preset's file, in the form exportedShaderText writes (port/src/ui/shader_preset_action.h): what it was made
# from, a preset or a shader by itself, then a line for each of its parameters. A file of an earlier version, or of an
# original that did not load, has only the values that are not the original's own.
ORIGINAL = re.compile(r'#reference "\.\./([^"\n]+\.slangp)"\n'
                      r'|shaders = "1"\nshader0 = "\.\./([^"\n]+\.slang)"\nfilter_linear0 = "false"\n', re.I)
SAVED_VALUE = re.compile(r'([^\s#"=][^"=]*) = "([-+]?(?:[0-9]+\.?[0-9]*|\.[0-9]+)(?:e[-+]?[0-9]+)?)"', re.I)

UNITY = 128  # the weights of a row that keeps the brightness
PHASES = 16
MASK_MOST = 16  # cells across and down

# The shaders work on light, a filter and a mask on the signal: light is signal to this power on a usual display.
DISPLAY_GAMMA = 2.2
HALF_SINC = 1.8955  # where sin(x)/x is a half

# The numbers below are this tool's own choices, for what the table does not say. Widths are standard deviations.
HALF_PIXEL = 0.5     # the spot of a sharpness of 1, in pixels
HARD_EDGE = 0.15     # the spot of an edge with no blur at all: above 0, so pixels of uneven size do not show
PLAIN_BEAM = 0.3     # the beam of a setup whose values give no width, in lines
PLAIN_MASK = 0.3     # what the mask of a setup whose values give no strength takes from unlit channels
CABLE = 0.35         # how much a composite cable at full strength widens the spot, in pixels
SOFT_FOCUS = 0.2     # how much each step of NewPixie's blur widens the spot, in pixels or lines

# Mask tiles: a cell's letter is its lit channels (M: red and blue; a dot: none).
CHANNELS = {"R": 4, "G": 2, "B": 1, "M": 5, ".": 0}
STRIPES = ["RGB"]                                  # an aperture grille
PAIRS = ["MG"]                                     # the same in two cells, finer
DOTS = ["MG", "GM"]                                # a dot mask: each row's dots between those of the one above
SLOTS = ["RGBRGB", "RGB...", "RGBRGB", "...RGB"]   # a slot mask: bars between the slots, half a slot apart


class PresetError(TableError):
    """The file is not a saved preset that filters can be made from."""


class Values(dict):
    """A look's values by name. One that is not there is noted in `missing`, for look_of to name them all, and has no
    number until then."""

    def __init__(self, values: list[tuple[str, str]]):
        super().__init__((name, float(value)) for name, value in values)
        self.missing: list[str] = []

    def __missing__(self, name: str) -> float:
        self.missing.append(name)
        return nan

    def choice(self, name: str, known: dict):
        """What the value stands for, of the ones this tool knows."""
        value = self[name]
        if name not in self:
            return next(iter(known.values()))  # (for a look that look_of refuses)
        if value not in known:
            raise TableError(f"{name}={value:g} has no mapping (known: {', '.join(map(str, known))})")
        return known[value]


class Beam(NamedTuple):
    """A line's beam from top to bottom."""
    width: float               # in lines
    glow: float = 0.0          # light over everything, as a share of the line's: it fills the gaps between lines
    strength: float = 1.0      # how much of the scanlines is drawn: 0 none, 1 all
    hard: bool = False         # a sinc's middle lobe, steeper than a Gaussian of the same width at half its height
    mix: float | None = None   # the spot that mixes a line with the next, when it is not the beam

    def light(self, distance: float) -> float:
        if not self.hard:
            return exp(-distance ** 2 / (2 * self.width ** 2))
        x = distance / self.width * HALF_SINC / sqrt(2 * log(2))
        return 1.0 if x == 0 else max(0.0, sin(x) / x) if x < pi else 0.0


class Look(NamedTuple):
    across: float              # the horizontal spot, in pixels
    beam: Beam
    mask: list[str] | None     # the mask file's rows


def halving(power: float) -> float:
    """The width of a spot that falls by 2 to the (power * distance squared)."""
    return sqrt(1 / (2 * log(2) * power))


def signal(light: float) -> float:
    return max(0.0, light) ** (1 / DISPLAY_GAMMA)


def mask(tile: list[str], unlit: float, lit: float = 1.0, wide: int = 1) -> list[str]:
    """A mask's rows, its channels' levels given in light. A level that a digit cannot hold is the nearest it can."""
    gain = min(15, max(0, round(16 * (signal(lit) - 1))))
    level = min(15, round(16 * signal(unlit)))
    return [",".join(f"{CHANNELS[cell]}{gain:x}{level:x}" for cell in row for _ in range(wide)) for row in tile]


# ---- the setups --------------------------------------------------------------------------------------------------
# What each value drives. In all of them the values that keep the picture flat, whole and still (curvature, corners,
# borders, interlacing, noise, vignette) have no counterpart, and need none: the filters do none of that.


def crt_geom(v: Values) -> Look:
    # SHARPER: how many times finer than the picture the shader reads across, so the spot is that much narrower.
    # scanline_weight: the beam's width in lines. DOTMASK: how much the mask takes from the unlit channels.
    # No counterpart: the beam's growth with brightness.
    return Look(HALF_PIXEL / v["SHARPER"], Beam(v["scanline_weight"]), mask(DOTS, 1 - v["DOTMASK"]))


def crt_easymode(v: Values) -> Look:
    # SHARPNESS_H and SHARPNESS_V: 1 is a hard edge between pixels or lines, 0 a spot half a pixel wider.
    # SCANLINE_STRENGTH: how much of a plain beam's scanlines is drawn. MASK_STRENGTH: as DOTMASK. BRIGHT_BOOST: the
    # filters keep to a brightness of 1 or less, so the mask's cells carry it, as far as unlit ones can.
    boost = v["BRIGHT_BOOST"]
    return Look(HARD_EDGE + HALF_PIXEL * (1 - v["SHARPNESS_H"]),
                Beam(PLAIN_BEAM, strength=v["SCANLINE_STRENGTH"], mix=HARD_EDGE + HALF_PIXEL * (1 - v["SHARPNESS_V"])),
                mask(STRIPES, (1 - v["MASK_STRENGTH"]) * boost, boost))


def crt_hyllian(v: Values) -> Look:
    # SHARPNESS_HACK: as CRT-Geom's SHARPER. SCANLINES_SHAPE: 0 a sinc, 1 a Gaussian.
    # The table gives no width for the beam and no strength for the grille it names: both are the plain ones.
    # No counterpart, and none needed: GLOW_ENABLE, which is off.
    return Look(HALF_PIXEL / v["SHARPNESS_HACK"],
                Beam(PLAIN_BEAM, hard=v.choice("SCANLINES_SHAPE", {0: True, 1: False})),
                mask(STRIPES, 1 - PLAIN_MASK))


def crt_lottes(v: Values) -> Look:
    # hardPix and hardScan: the powers of two by which the spot falls across and down. bloomAmount: only the light it
    # puts between the lines. shadowMask: 2 is upright stripes. maskLight and maskDark: the light of the lit and the
    # unlit channels. brightBoost: in the mask, as Easymode's.
    boost = v["brightBoost"]
    return Look(halving(-v["hardPix"]), Beam(halving(-v["hardScan"]), glow=v["bloomAmount"]),
                mask(v.choice("shadowMask", {2: STRIPES}), v["maskDark"] * boost, v["maskLight"] * boost))


def crt_royale(v: Values) -> Look:
    # beam_horiz_sigma: the spot across. beam_max_sigma: the beam's width where it is brightest, taken for all of it.
    # halation_weight, diffusion_weight and bloom_excess: only the light they put between the lines. mask_type: 1 is a
    # slot mask; mask_triad_size_desired: a triad's width in the display's pixels, one or two cells a stripe. The table
    # gives no strength for it: the plain one.
    # No counterpart: beam_min_sigma (the beam's width where it is dark), crt_gamma; levels_contrast 1 changes nothing.
    return Look(v["beam_horiz_sigma"],
                Beam(v["beam_max_sigma"], glow=v["halation_weight"] + v["diffusion_weight"] + v["bloom_excess"]),
                mask(v.choice("mask_type", {1: SLOTS}), 1 - PLAIN_MASK,
                     wide=v.choice("mask_triad_size_desired", {3: 1, 6: 2})))


def crt_guest_advanced(v: Values) -> Look:
    # h_sharp: the power of two by which the spot falls across. halation, bloom and glow: only the light they put
    # between the lines. maskstr: as DOTMASK. The table gives no width for the beam: the plain one; and no kind of mask:
    # the pairs of its NTSC setup.
    # No counterpart: s_sharp (what a pixel takes off its neighbours: no weight here is below 0). CP and WP turn the
    # shader's own colours off, and the filters have none.
    return Look(halving(v["h_sharp"]), Beam(PLAIN_BEAM, glow=v["halation"] + v["bloom"] + v["glow"]),
                mask(PAIRS, 1 - v["maskstr"]))


def crt_consumer(v: Values) -> Look:
    # PRE_SCALE: how many times the picture is enlarged before it is smoothed: as CRT-Geom's SHARPER. glow_str: only the
    # light it puts between the lines. The table gives no width for the beam: the plain one; and it names no mask.
    # No counterpart: blurx and blury (the convergence error: a filter is the same for all three colours).
    return Look(HALF_PIXEL / v["PRE_SCALE"], Beam(PLAIN_BEAM, glow=v["glow_str"]), None)


def crt_guest_advanced_ntsc(v: Values) -> Look:
    # h_sharp, halation, bloom, glow and maskstr: as CRT-Guest-Advanced. cust_artifacting: what a composite cable does
    # to fine detail, as far as a filter can: a wider spot. scanline1 and scanline2: the powers of two by which the
    # beam falls at its middle and its edge, their mean here; beam_max: a factor of both where the beam is bright,
    # taken for all of it. shadowMask: 0 is pairs of cells.
    # No counterpart: cust_fringing and the colours of cust_artifacting, beam_min (the beam where it is dark), s_sharp;
    # wp_saturation 1 changes nothing.
    return Look(hypot(halving(v["h_sharp"]), CABLE * v["cust_artifacting"]),
                Beam(halving((v["scanline1"] + v["scanline2"]) / 2 * v["beam_max"]),
                     glow=v["halation"] + v["bloom"] + v["glow"]),
                mask(v.choice("shadowMask", {0: PAIRS}), 1 - v["maskstr"]))


def newpixie_crt(v: Values) -> Look:
    # blur_x and blur_y: steps by which the spot is wider than a plain beam, across and down. The table names no mask.
    # No counterpart: ghosting (a filter reaches two pixels, a ghost lies further away).
    return Look(PLAIN_BEAM + SOFT_FOCUS * v["blur_x"], Beam(PLAIN_BEAM + SOFT_FOCUS * v["blur_y"]), None)


SETUPS: dict[str, Callable[[Values], Look]] = {
    "crt-geom": crt_geom,
    "crt-easymode": crt_easymode,
    "crt-hyllian": crt_hyllian,
    "crt-lottes": crt_lottes,
    "crt-royale": crt_royale,
    "crt-guest-advanced": crt_guest_advanced,
    "crt-consumer": crt_consumer,
    "crt-guest-advanced-ntsc": crt_guest_advanced_ntsc,
    "newpixie-crt": newpixie_crt,
}


# ---- the files ---------------------------------------------------------------------------------------------------

def distances(phase: float) -> list[float]:
    """How far the four pixels are from a point `phase` of the way from the second to the third."""
    return [1 + phase, phase, 1 - phase, 2 - phase]


def filter_rows(spot: float, brightness: Callable[[float], float]) -> list[list[int]]:
    """The rows of a Gaussian spot's shares of the four pixels, each row's sum the brightness there."""
    out = []
    for number in range(PHASES // 2 + 1):
        phase = number / PHASES
        weights = [exp((phase ** 2 - d ** 2) / (2 * spot ** 2)) for d in distances(phase)]
        if number == 0:
            weights[3] = 0.0  # as far as the pixel two before, which has no weight
        whole = UNITY * brightness(phase)
        row = [round(whole * weight / sum(weights)) for weight in weights]
        # The rounding's rest goes to the nearest pixel, or to the two halfway between them.
        if number == PHASES // 2:
            row[1] = row[2] = round(whole / 2) - row[0]
        else:
            row[1] += round(whole) - sum(row)
        out.append(row)
    return out + [row[::-1] for row in out[-2:0:-1]]  # (the way to the next pixel is the same from both ends)


def scanlines(beam: Beam) -> Callable[[float], float]:
    """The signal of an evenly lit picture between a line (0) and the next (1), 1 on the line."""
    def light(phase: float) -> float:
        return sum(map(beam.light, distances(phase))) + beam.glow

    return lambda phase: 1 - beam.strength * (1 - min(1.0, signal(light(phase) / light(0))))


def look_of(name: str, setup: str, pairs: list[tuple[str, str]],
            source: str = "the table, which its filters are made from") -> Look:
    """The look of a setup with these values, name and number each; name and source are for the errors."""
    if setup not in SETUPS:
        raise TableError(f"{name}: no mapping for the setup {setup}")
    try:
        values = Values(pairs)
        look = SETUPS[setup](values)
    except TableError as error:
        raise TableError(f"{name}: {error}") from None
    except (ArithmeticError, ValueError) as error:
        raise TableError(f"{name}: its values make no filter ({error})") from None
    if values.missing:
        raise TableError(f"{name}: no {', '.join(values.missing)} in {source}")
    for what, width in (("spot across", look.across), ("beam", look.beam.width), ("spot down", look.beam.mix)):
        if width is not None and not 0 < width <= 1:
            raise TableError(f"{name}: a {what} {width:.3g} wide, want more than 0 and at most 1")
    if look.beam.glow < 0 or not 0 <= look.beam.strength <= 1:
        raise TableError(f"{name}: its values make no scanlines (glow {look.beam.glow:g}, "
                         f"strength {look.beam.strength:g})")
    return look


def look_files(name: str, look: Look) -> dict[str, str]:
    """{path in the folder: its text} for one look."""
    out = {}
    beam = look.beam
    title = "".join(letter if " " <= letter <= "~" else "?" for letter in name)
    for kind, note, rows in (
        ("horizontal", f"a spot of {look.across:.2f} pixels", filter_rows(look.across, lambda _: 1.0)),
        ("vertical", f"a beam of {beam.width:.2f} lines", filter_rows(beam.mix or beam.width, scanlines(beam))),
    ):
        out[f"Filters/{name}-{kind}.txt"] = "\n".join([
            f"# {title}, {kind} filter: {note} (standard deviation)",
            "# An approximation, made from the Xenogears port's shader settings by tools/mister_filters.py",
            *(",".join(map(str, row)) for row in rows)]) + "\n"
    if look.mask is not None:
        width, height = look.mask[0].count(",") + 1, len(look.mask)
        if max(width, height) > MASK_MOST:
            raise TableError(f"{name}: a mask of {width} by {height} cells, at most {MASK_MOST} fit")
        # No comment in these: whether a mask file may have one is not known here.
        out[f"Shadow_Masks/{name}-mask.txt"] = "\n".join(["v2", f"{width},{height}", *look.mask]) + "\n"
    return out


def files(text: str) -> dict[str, str]:
    """{path in the folder: its text} for every look of the table in shaders.cpp's text."""
    looks = {}
    for file, preset in shader_presets.presets(text).items():
        name = file.removesuffix(".slangp")
        looks[name] = look_of(name, name.rpartition("-")[0], VALUE.findall(preset))
    for setup in SETUPS:
        across = [looks[f"{setup}-{variant.lower()}"].across for variant in VARIANTS]
        if across != sorted(across):
            raise TableError(f"{setup}: {', '.join(VARIANTS)} are not from sharp to soft "
                             f"(spots of {', '.join(f'{width:.3g}' for width in across)} pixels)")
    return {path: text for name, look in looks.items() for path, text in look_files(name, look).items()}


def saved_files(path: Path) -> dict[str, str]:
    """{path in the folder: its text} for the saved preset in a file of the menu's Export slang preset."""
    try:
        text = path.read_text(encoding="utf-8-sig")
    except UnicodeDecodeError:
        text = ""
    original = ORIGINAL.match(text)
    if original is None or path.suffix.lower() != ".slangp":
        raise PresetError(f"{path.name}: not a file that Export slang preset in the port's menu writes")
    file = original[1] or original[2]
    setup = file.rpartition("/")[2].lower().removesuffix(".slangp")
    if setup not in SETUPS:
        raise PresetError(f"{path.name}: made from {file}, and only a preset made from one of the nine setups has "
                          f"filters ({', '.join(SETUPS)})")
    values = []
    for line in filter(None, text[original.end():].split("\n")):
        value = SAVED_VALUE.fullmatch(line)
        if value is None or not isfinite(float(value[2])):
            raise PresetError(f'{path.name}: {line!r} is not name = "number"')
        values.append((value[1], value[2]))
    look = look_of(path.name, setup, values, "the file, which its filters are made from. An earlier version of the port "
                   "left out the values that are the same in the original preset: export the preset again, or add a line "
                   'name = "number" for each')
    return look_files(path.stem, look)


def differences(want: dict[str, str], folder: Path) -> list[str]:
    """What the folder has otherwise than `want`, a line for each file. Its pages are not looked at."""
    out = []
    there = {p.relative_to(folder).as_posix() for p in folder.rglob("*") if not p.is_dir()} - PAGES
    for name, text in want.items():
        if name not in there:
            out.append(f"{name}: missing")
            continue
        data = (folder / name).read_bytes()
        if data == text.encode("ascii"):
            continue
        lines = zip_longest(data.decode("latin-1").splitlines(), text.splitlines())
        at = next(((n, got, right) for n, (got, right) in enumerate(lines, 1) if got != right), None)
        out.append(f"{name}: line {at[0]} is {at[1]!r}, the table gives {at[2]!r}" if at
                   else f"{name}: its line endings differ")
    return out + [f"{name}: no look of the table (remove it)" for name in sorted(there - want.keys())]


def write(out: dict[str, str], folder: Path) -> None:
    for name, text in out.items():
        (folder / name).parent.mkdir(parents=True, exist_ok=True)
        (folder / name).write_bytes(text.encode("ascii"))


def save_preset(preset: Path, folder: Path) -> int:
    """Write the saved preset's files. The port's own folder stays as it is: --check wants no other file there."""
    try:
        out = saved_files(preset)
        for name in out:
            if FOLDER.resolve() in (folder / name).resolve().parents:
                raise PresetError(f"{folder} is the folder of the port's own filters: give another one")
        write(out, folder)
    except (OSError, TableError) as error:
        sys.exit(f"mister_filters: {error}")
    print(f"mister_filters: {len(out)} files written")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    form = ap.add_mutually_exclusive_group()
    form.add_argument("--check", action="store_true", help="compare the files with the table and write nothing")
    form.add_argument("--preset", type=Path, metavar="FILE.slangp",
                      help="write the files of this saved preset, exported in the port's menu, into --folder")
    ap.add_argument("--table", type=Path, default=TABLE, help="the C++ file with the table")
    ap.add_argument("--folder", type=Path, help="the files' folder (without --preset: the port's own)")
    a = ap.parse_args()
    if a.preset is not None:
        if a.folder is None:
            ap.error("--preset needs --folder, the folder to write the files into")
        return save_preset(a.preset, a.folder)
    a.folder = a.folder or FOLDER
    try:
        want = files(a.table.read_text(encoding="utf-8"))
    except (OSError, TableError) as error:
        sys.exit(f"mister_filters: {a.table}: {error}")
    if not a.check:
        write(want, a.folder)
    if faults := differences(want, a.folder):
        print("\n".join(faults), file=sys.stderr)
        sys.exit(f"mister_filters: {len(faults)} of the files in {a.folder} are not the table's "
                 "(python tools/mister_filters.py writes them)")
    print(f"mister_filters: {len(want)} files {'as the table gives them' if a.check else 'written'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
