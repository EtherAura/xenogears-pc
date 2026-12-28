#!/usr/bin/env python3
"""The MiSTer FPGA filters and shadow masks of the recommended CRT setups (tools/mister_filters.py).

The files kept in the repository, read here by a strict reader of their own formats, and the tool on temporary copies: a
changed, a missing or an extra file and a table it cannot map each make it fail, and such a table writes nothing. The
files of a saved preset (--preset) go through the same readers. No MiSTer is run: this proves the files' form and their
order, not how a picture looks.
"""

import contextlib
import io
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import mister_filters
import shader_presets

# The names players choose from, as the menu has them and as the files do.
SETUPS = {
    "crt-geom": "CRT-Geom", "crt-easymode": "CRT-Easymode", "crt-hyllian": "CRT-Hyllian", "crt-lottes": "CRT-Lottes",
    "crt-royale": "CRT-Royale", "crt-guest-advanced": "CRT-Guest-Advanced", "crt-consumer": "CRT-Consumer",
    "crt-guest-advanced-ntsc": "CRT-Guest-Advanced NTSC", "newpixie-crt": "NewPixie",
}
VARIANTS = {"sharp": ("Sharp", "くっきり"), "standard": ("Standard", "標準"), "soft": ("Soft", "やわらか")}
NO_MASK = {"crt-consumer", "newpixie-crt"}
LOOKS = [f"{setup}-{variant}" for setup in SETUPS for variant in VARIANTS]
SOURCE = mister_filters.TABLE.read_text(encoding="utf-8")


def look_files(look):
    """The files of a look: horizontal, vertical and, where its setup has one, mask"""
    kinds = [f"Filters/{look}-horizontal.txt", f"Filters/{look}-vertical.txt"]
    return kinds if look.rpartition("-")[0] in NO_MASK else [*kinds, f"Shadow_Masks/{look}-mask.txt"]


FILES = [name for look in LOOKS for name in look_files(look)]


def lines_of(path):
    text = path.read_bytes().decode("ascii")
    assert text.endswith("\n") and not re.search(r"[\r\t]|\n\n| \n", text), f"{path.name}: line endings or blanks"
    return text.splitlines()


def read_filter(path):
    """The 16 rows of a filter file, comments only before them"""
    lines = lines_of(path)
    while lines[0].startswith("#"):
        del lines[0]
    assert len(lines) == 16, f"{path.name}: {len(lines)} rows"
    for line in lines:
        assert re.fullmatch(r"-?\d{1,3}(,-?\d{1,3}){3}", line), f"{path.name}: {line!r}"
    rows = [[int(tap) for tap in line.split(",")] for line in lines]
    assert all(-128 <= tap <= 255 for row in rows for tap in row), f"{path.name}: a tap out of range"
    return rows


def read_mask(path):
    """The rows of a shadow mask file, (lit channels, gain, level) for a cell"""
    version, size, *lines = lines_of(path)
    assert version == "v2", f"{path.name}: {version!r}"
    assert re.fullmatch(r"\d{1,2},\d{1,2}", size), f"{path.name}: {size!r}"
    width, height = map(int, size.split(","))
    assert 1 <= width <= 16 and 1 <= height <= 16 and len(lines) == height, f"{path.name}: {size}, {len(lines)} rows"
    for line in lines:
        assert re.fullmatch(r"[0-7][0-9a-f]{2}(,[0-7][0-9a-f]{2})*", line), f"{path.name}: {line!r}"
        assert line.count(",") + 1 == width, f"{path.name}: {line!r} is not {width} cells"
    return [[tuple(int(digit, 16) for digit in cell) for cell in line.split(",")] for line in lines]


def spread(rows):
    """How far a filter's weights lie from the point they are for: the softer, the more"""
    return sum(tap * (at - 1 - phase / 16) ** 2 for phase, row in enumerate(rows) for at, tap in enumerate(row))


class CommittedFiles(unittest.TestCase):
    def each_filter(self, kind, test):
        for look in LOOKS:
            with self.subTest(look, kind=kind):
                test(look, read_filter(mister_filters.FOLDER / f"Filters/{look}-{kind}.txt"))

    def test_check_passes(self):
        done = subprocess.run([sys.executable, mister_filters.__file__, "--check"], capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stderr)

    def test_the_27_looks_have_their_files(self):
        self.assertEqual(len(LOOKS), 27)
        folder = mister_filters.FOLDER
        there = [p.relative_to(folder).as_posix() for p in folder.rglob("*") if p.is_file()]
        self.assertEqual(sorted(there), sorted([*FILES, "README.md", "README.ja.md"]))

    def test_horizontal_filters_keep_the_brightness(self):
        self.each_filter("horizontal", lambda _, rows: self.assertEqual([sum(row) for row in rows], [128] * 16))

    def test_vertical_filters(self):
        def test(look, rows):
            sums = [sum(row) for row in rows]
            self.assertEqual(sums[0], 128)
            self.assertGreaterEqual(min(sums), 0)
            self.assertEqual(sums[:9], sorted(sums[:9], reverse=True), "darkest halfway between two lines")
            if not look.startswith("newpixie-crt"):  # (its beams are so wide that they run together)
                self.assertLess(sums[8], 116, "no scanlines")

        self.each_filter("vertical", test)

    def test_filters_are_symmetric(self):
        def test(_, rows):
            self.assertEqual(rows[0], [rows[0][2], rows[0][1], rows[0][0], 0])
            for phase in range(1, 16):
                self.assertEqual(rows[phase], rows[16 - phase][::-1], f"phase {phase}")

        self.each_filter("horizontal", test)
        self.each_filter("vertical", test)

    def test_sharp_standard_soft(self):
        for setup in SETUPS:
            with self.subTest(setup):
                sharp, standard, soft = (
                    read_filter(mister_filters.FOLDER / f"Filters/{setup}-{variant}-horizontal.txt")
                    for variant in VARIANTS)
                self.assertLess(spread(sharp), spread(standard))
                self.assertLess(spread(standard), spread(soft))
                for phase in range(8):  # the nearest pixel's weight
                    self.assertGreaterEqual(sharp[phase][1], standard[phase][1], f"phase {phase}")
                    self.assertGreaterEqual(standard[phase][1], soft[phase][1], f"phase {phase}")

    def test_masks(self):
        for look in LOOKS:
            if look.rpartition("-")[0] in NO_MASK:
                continue
            with self.subTest(look):
                rows = read_mask(mister_filters.FOLDER / f"Shadow_Masks/{look}-mask.txt")
                cells = [cell for row in rows for cell in row]
                lit = [sum(channels >> bit & 1 for channels, _, _ in cells) for bit in (2, 1, 0)]
                self.assertEqual(lit, [lit[0]] * 3, "red, green and blue are lit in as many cells each")
                self.assertGreater(lit[0], 0)
                self.assertTrue(all(level < 16 + gain for _, gain, level in cells))

    def test_the_pages_tables(self):
        for page, language in (("README.md", 0), ("README.ja.md", 1)):
            text = (mister_filters.FOLDER / page).read_text(encoding="utf-8")
            rows = [[cell.strip() for cell in line.strip("|").split("|")]
                    for line in text.splitlines() if line.startswith("|") and ".txt`" in line]
            want = []
            for look in LOOKS:
                setup, _, variant = look.rpartition("-")
                label = ("{} ({})", "{}（{}）")[language].format(SETUPS[setup], VARIANTS[variant][language])
                names = [f"`{Path(name).name}`" for name in look_files(look)]
                want.append([label, *names, *[("none", "なし")[language]] * (3 - len(names))])
            self.assertEqual(rows, want, page)
            named = re.findall(r"`([\w-]+\.txt)`", text)
            self.assertEqual(sorted(named), sorted(Path(name).name for name in FILES), page)


class OnCopies(unittest.TestCase):
    def setUp(self):
        temp = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.folder = temp / "mister"
        self.source = temp / "shaders.cpp"
        self.source.write_text(SOURCE, encoding="utf-8")
        shutil.copytree(mister_filters.FOLDER, self.folder)

    def contents(self):
        return {p.relative_to(self.folder).as_posix(): p.read_bytes() for p in self.folder.rglob("*") if p.is_file()}

    def run_tool(self, *args):
        return subprocess.run([sys.executable, mister_filters.__file__, "--table", str(self.source), "--folder",
                               str(self.folder), *args], capture_output=True, text=True)

    def check_fails(self, message):
        """--check fails with the message, and leaves the folder as it was"""
        before = self.contents()
        done = self.run_tool("--check")
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertRegex(done.stderr, message)
        self.assertEqual(self.contents(), before)

    def test_untouched_copies_pass(self):
        done = self.run_tool("--check")
        self.assertEqual(done.returncode, 0, done.stderr)

    def test_a_changed_tap(self):
        path = self.folder / "Filters/crt-lottes-sharp-horizontal.txt"
        text = path.read_text(encoding="ascii")
        row = text.splitlines()[-8]  # halfway
        self.assertEqual(row, "0,64,64,0")
        path.write_text(text.replace(row, "0,65,63,0"), encoding="ascii")
        self.check_fails(r"Filters/crt-lottes-sharp-horizontal\.txt: line \d+ is '0,65,63,0', "
                         r"the table gives '0,64,64,0'")

    def test_a_missing_file(self):
        (self.folder / "Shadow_Masks/crt-royale-soft-mask.txt").unlink()
        self.check_fails(r"Shadow_Masks/crt-royale-soft-mask\.txt: missing")

    def test_an_extra_file(self):
        for name in ("Filters/crt-geom-softer-vertical.txt", "crt-geom.txt"):
            shutil.copy(self.folder / "Filters/crt-geom-soft-vertical.txt", self.folder / name)
            self.check_fails(rf"{re.escape(name)}: no look of the table")
            self.assertEqual(self.run_tool().returncode, 1, "written with an extra file left there")
            (self.folder / name).unlink()

    def test_written_anew(self):
        before = self.contents()
        shutil.rmtree(self.folder / "Filters")
        shutil.rmtree(self.folder / "Shadow_Masks")
        done = self.run_tool()
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(self.contents(), before)

    def test_tables_it_cannot_map(self):
        cases = [
            ('{"crt-geom.slangp"', '{"crt-geometry.slangp"',
             "crt-geometry-sharp: no mapping for the setup crt-geometry"),
            ("scanline_weight=0.3;", "", "crt-geom-sharp: no scanline_weight in the table"),
            ("SCANLINES_SHAPE=0", "SCANLINES_SHAPE=2", "crt-hyllian-sharp: SCANLINES_SHAPE=2 has no mapping"),
            ('"SHARPER=3", "SHARPER=2"', '"SHARPER=2", "SHARPER=3"', "crt-geom: .* are not from sharp to soft"),
            ("SHARPER=2", "SHARPER=0", "crt-geom-standard: its values make no filter"),
            ("hardPix=-5", "hardPix=5", "crt-lottes-standard: its values make no filter"),
            ("beam_max_sigma=0.3;", "beam_max_sigma=3;", "crt-royale-soft: a beam 3 wide"),
            ("SHARPER=2", "SHARPER=two", "'SHARPER=two' is not name=number"),
        ]
        for old, new, message in cases:
            with self.subTest(message):
                self.assertEqual(SOURCE.count(old), 1, old)
                self.source.write_text(SOURCE.replace(old, new), encoding="utf-8")
                self.check_fails(message)
                before = self.contents()
                done = self.run_tool()
                self.assertEqual(done.returncode, 1, done.stdout)
                self.assertRegex(done.stderr, message)
                self.assertEqual(self.contents(), before, "written from such a table")

    def test_a_changed_table(self):
        self.source.write_text(SOURCE.replace("hardScan=-16;", "hardScan=-15;"), encoding="utf-8")
        self.check_fails(r"^Filters/crt-lottes-sharp-vertical\.txt: line \d+ is .*\nmister_filters: 1 of the files")


class Mapping(unittest.TestCase):
    """What each value of the table drives: it changes those files and no others, and without it there is none."""

    # setup: {value: the kinds of file it drives}
    DRIVES = {
        "crt-geom": {"SHARPER": "horizontal", "scanline_weight": "vertical", "DOTMASK": "mask"},
        "crt-easymode": {"SHARPNESS_H": "horizontal", "SHARPNESS_V": "vertical", "SCANLINE_STRENGTH": "vertical",
                         "MASK_STRENGTH": "mask", "BRIGHT_BOOST": "mask"},
        "crt-hyllian": {"SHARPNESS_HACK": "horizontal", "SCANLINES_SHAPE": "vertical"},
        "crt-lottes": {"hardPix": "horizontal", "hardScan": "vertical", "bloomAmount": "vertical", "maskDark": "mask",
                       "maskLight": "mask", "brightBoost": "mask", "shadowMask": None},
        "crt-royale": {"beam_horiz_sigma": "horizontal", "beam_max_sigma": "vertical", "halation_weight": "vertical",
                       "diffusion_weight": "vertical", "bloom_excess": "vertical", "mask_triad_size_desired": "mask",
                       "mask_type": None},
        "crt-guest-advanced": {"h_sharp": "horizontal", "halation": "vertical", "bloom": "vertical",
                               "glow": "vertical", "maskstr": "mask"},
        "crt-consumer": {"PRE_SCALE": "horizontal", "glow_str": "vertical"},
        "crt-guest-advanced-ntsc": {"h_sharp": "horizontal", "cust_artifacting": "horizontal", "scanline1": "vertical",
                                    "scanline2": "vertical", "beam_max": "vertical", "halation": "vertical",
                                    "bloom": "vertical", "glow": "vertical", "maskstr": "mask", "shadowMask": None},
        "newpixie-crt": {"blur_x": "horizontal", "blur_y": "vertical"},
    }
    # Another value for the soft look, where a tenth less is not one the setup knows, or too little for a mask's levels,
    # which are sixteenths.
    OTHER = {"SCANLINES_SHAPE": "0", "mask_triad_size_desired": "6", "DOTMASK": "0.5", "MASK_STRENGTH": "0.5",
             "maskstr": "0.7", "BRIGHT_BOOST": "1.5", "SHARPNESS_V": "0.6", "maskDark": "0.2", "maskLight": "1.8",
             "brightBoost": "1.5"}

    def with_row(self, setup, change):
        """The table's text with the setup's row changed"""
        row = re.search(rf'    \{{"{setup}\.slangp".*?\}}\}},\n', SOURCE, re.S)
        changed = change(row[0])
        self.assertNotEqual(changed, row[0])
        return SOURCE[:row.start()] + changed + SOURCE[row.end():]

    def test_every_setup(self):
        self.assertEqual(list(self.DRIVES), list(SETUPS))

    def test_a_changed_value_changes_its_files(self):
        before = mister_filters.files(SOURCE)
        for setup, drives in self.DRIVES.items():
            for name, kind in drives.items():
                if kind is None:  # (one known value only)
                    continue
                with self.subTest(setup=setup, value=name):
                    def another(row):
                        last = list(re.finditer(rf"\b{name}=(-?[\d.]+)", row))[-1]
                        value = self.OTHER.get(name) or f"{float(last[1]) * 0.9:g}"
                        return f"{row[:last.start(1)]}{value}{row[last.end(1):]}"

                    after = mister_filters.files(self.with_row(setup, another))
                    changed = {path for path in after if after[path] != before[path]}
                    folder = "Shadow_Masks" if kind == "mask" else "Filters"
                    self.assertIn(f"{folder}/{setup}-soft-{kind}.txt", changed)
                    self.assertLessEqual(changed, {f"{folder}/{setup}-{variant}-{kind}.txt" for variant in VARIANTS})

    def test_a_value_that_is_not_there(self):
        for setup, drives in self.DRIVES.items():
            for name in drives:
                with self.subTest(setup=setup, value=name):
                    text = self.with_row(setup, lambda row: re.sub(rf"\b{name}=", f"{name}X=", row))
                    with self.assertRaisesRegex(mister_filters.TableError, rf"^{setup}-sharp: no {name} in the table"):
                        mister_filters.files(text)


def recommended(look):
    """{name: number} of a recommended look, each number as the menu writes one (%g: 1.0 is 1)"""
    text = shader_presets.presets(SOURCE)[f"{look}.slangp"]
    return {name: f"{float(value):g}" for name, value in mister_filters.VALUE.findall(text)}


def exported(original, values):
    """A saved preset's file as the menu's Export slang preset writes it: the form is exportedShaderText's
    (port/src/ui/shader_preset_action.h), which names this tool; a change there is a change here. `original` is the path
    in the shader folder of what the preset was made from. The menu gives every parameter of the original, changed or
    not; earlier versions gave only the values that are not the original's own."""
    head = (f'#reference "../{original}"\n' if original.endswith(".slangp")
            else f'shaders = "1"\nshader0 = "../{original}"\nfilter_linear0 = "false"\n')
    return head + "".join(f'{name} = "{value}"\n' for name, value in values.items())


class SavedPresets(unittest.TestCase):
    """--preset: the files of one exported preset."""

    def setUp(self):
        self.temp = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.out = self.temp / "my filters"

    def save(self, text, name="Living room"):
        path = self.temp / f"{name}.slangp"
        path.write_bytes(text.encode("utf-8"))
        return path

    def run_tool(self, *args):
        return subprocess.run([sys.executable, mister_filters.__file__, *map(str, args)], capture_output=True,
                              text=True)

    def written(self, text, name="Living room"):
        """{path: rows} of the preset's files, by the strict readers"""
        shutil.rmtree(self.out, ignore_errors=True)
        with contextlib.redirect_stdout(io.StringIO()):
            mister_filters.save_preset(self.save(text, name), self.out)  # (what --preset runs)
        return {p.relative_to(self.out).as_posix(): (read_mask if p.parent.name == "Shadow_Masks" else read_filter)(p)
                for p in self.out.rglob("*") if p.is_file()}

    def refused(self, message, *args):
        """The tool fails with the message and writes nothing, in the port's own folder neither"""
        def everything():
            return {p: p.read_bytes() for folder in (self.temp, mister_filters.FOLDER)
                    for p in folder.rglob("*") if p.is_file()}

        before = everything()
        done = self.run_tool(*args)
        self.assertNotEqual(done.returncode, 0, done.stdout)
        self.assertRegex(done.stderr, message)
        self.assertNotIn("Traceback", done.stderr)
        self.assertEqual(everything(), before)
        self.assertFalse(self.out.exists())

    def test_the_command(self):
        text = exported("crt/crt-consumer.slangp", recommended("crt-consumer-soft"))
        want = self.written(text, "夜 の TV")
        there = {p: p.read_bytes() for p in self.out.rglob("*") if p.is_file()}
        self.assertEqual(len(want), 2)
        shutil.rmtree(self.out)
        for _ in range(2):  # (the second time over the first one's files)
            done = self.run_tool("--preset", self.temp / "夜 の TV.slangp", "--folder", self.out)
            self.assertEqual(done.returncode, 0, done.stderr)
            self.assertEqual(done.stdout, "mister_filters: 2 files written\n")
            self.assertEqual({p: p.read_bytes() for p in self.out.rglob("*") if p.is_file()}, there)

    def test_the_recommended_values_give_the_recommended_files(self):
        for look in LOOKS:
            with self.subTest(look):
                setup = look.rpartition("-")[0]
                got = self.written(exported(f"crt/{setup}.slangp", recommended(look)))
                want = {name.replace(look, "Living room"):
                        (read_mask if "Masks" in name else read_filter)(mister_filters.FOLDER / name)
                        for name in look_files(look)}
                self.assertEqual(got, want)

    def test_every_parameter_of_the_original(self):
        # The menu writes the parameters in the shader's order, with those the table has no value for among them.
        for setup in SETUPS:
            with self.subTest(setup):
                values = recommended(f"{setup}-soft")
                every = {"FIRST_OF_ITS_OWN": "0", **dict(reversed(values.items())), "another": "-1.5", "tiny": "1e-07"}
                self.assertEqual(self.written(exported(f"crt/{setup}.slangp", every)),
                                 self.written(exported(f"crt/{setup}.slangp", values)))

    def test_a_changed_sharpness(self):
        across, down, mask = (f"{folder}/Living room-{kind}.txt" for folder, kind in (
            ("Filters", "horizontal"), ("Filters", "vertical"), ("Shadow_Masks", "mask")))
        for setup, name, sharper, softer in (("crt-geom", "SHARPER", "2.5", "1.5"),
                                             ("crt-easymode", "SHARPNESS_H", "0.95", "0.6"),
                                             ("crt-lottes", "hardPix", "-7", "-4"),
                                             ("crt-royale", "beam_horiz_sigma", "0.2", "0.4")):
            with self.subTest(setup):
                values = recommended(f"{setup}-standard")
                sharp, same, soft = (self.written(exported(f"crt/{setup}.slangp", values | {name: value}))
                                     for value in (sharper, values[name], softer))
                self.assertLess(spread(sharp[across]), spread(same[across]))
                self.assertLess(spread(same[across]), spread(soft[across]))
                for other in (down, mask):
                    self.assertEqual(sharp[other], same[other])
                    self.assertEqual(soft[other], same[other])

    def test_where_the_original_is(self):
        # The menu finds the setups in any subfolder of the shader folder, in any case.
        values = recommended("crt-geom-soft")
        want = self.written(exported("crt/crt-geom.slangp", values))
        for original in ("crt-geom.slangp", "slang shaders/été/crt-geom.slangp", "CRT/CRT-Geom.slangp"):
            with self.subTest(original):
                self.assertEqual(self.written(exported(original, values)), want)

    def test_a_file_changed_by_hand(self):
        # A line added at the end, as the tool's error says, by an editor with line endings and a mark of its own.
        values = recommended("crt-geom-soft")
        want = self.written(exported("crt/crt-geom.slangp", values))
        dotmask = values.pop("DOTMASK")
        text = exported("crt/crt-geom.slangp", values) + f'\nDOTMASK = "{dotmask}"'
        self.assertEqual(self.written("\ufeff" + text.replace("\n", "\r\n")), want)

    def test_names(self):
        text = exported("crt/crt-geom.slangp", recommended("crt-geom-sharp"))
        for name, title in (("My living room, 50% ###", "My living room, 50% ###"), ("夜のテレビ", "?????"),
                            ("été 2-1a2b3c4d", "?t? 2-1a2b3c4d"), ("v1.5", "v1.5")):
            with self.subTest(name):
                self.assertEqual(sorted(self.written(text, name)),
                                 [f"Filters/{name}-horizontal.txt", f"Filters/{name}-vertical.txt",
                                  f"Shadow_Masks/{name}-mask.txt"])
                for kind in ("horizontal", "vertical"):
                    first = lines_of(self.out / f"Filters/{name}-{kind}.txt")[0]
                    self.assertTrue(first.startswith(f"# {title}, {kind} filter: "), first)

    def test_presets_it_refuses(self):
        geom, lottes = recommended("crt-geom-standard"), recommended("crt-lottes-soft")
        good = exported("crt/crt-geom.slangp", geom)
        menu = "Living room.slangp: not a file that Export slang preset"
        nine = "Living room.slangp: made from {}, and only a preset made from one of the nine setups"
        cases = [
            ("", menu),
            ("shaders = 1\nshader0 = crt-geom.slang\n", menu),
            ('#reference "crt-geom.slangp"\nSHARPER = "2"\n', menu),
            (good + "SHARPER=2\n", """'SHARPER=2' is not name = "number\""""),
            (exported("crt/crt-geom.slangp", geom | {"DOTMASK": "half"}), """'DOTMASK = "half"' is not name"""),
            (exported("crt/crt-geom.slangp", geom | {"DOTMASK": "nan"}), """'DOTMASK = "nan"' is not name"""),
            (exported("crt/crt-geom.slangp", geom | {"DOTMASK": "1e999"}), """'DOTMASK = "1e999"' is not name"""),
            (exported("crt/tube.slangp", geom), nine.format("crt/tube.slangp")),
            (exported("crt/shaders/crt-geom.slang", geom), nine.format("crt/shaders/crt-geom.slang")),
            (exported("slang/crt-geom-sharp.slangp", geom), nine.format("slang/crt-geom-sharp.slangp")),
            (exported("crt/crt-geom.slangp", geom | {"SHARPER": "0"}), "its values make no filter"),
            (exported("crt/crt-geom.slangp", geom | {"SHARPER": "0.25"}), "a spot across 2 wide, want more than 0"),
            (exported("crt/crt-lottes.slangp", lottes | {"hardPix": "0"}), "its values make no filter"),
            (exported("crt/crt-lottes.slangp", lottes | {"bloomAmount": "-1"}), "its values make no scanlines"),
            (exported("crt/crt-lottes.slangp", lottes | {"shadowMask": "3"}), "shadowMask=3 has no mapping"),
        ]
        for text, message in cases:
            with self.subTest(message):
                self.refused(message, "--preset", self.save(text), "--folder", self.out)

    def test_values_that_are_not_in_the_file(self):
        # As in a file of an earlier version, which had only the values that are not the original's own.
        for setup, drives in Mapping.DRIVES.items():
            for look in (f"{setup}-{variant}" for variant in VARIANTS):
                for name in drives:
                    with self.subTest(look, value=name):
                        values = recommended(look)
                        del values[name]
                        path = self.save(exported(f"crt/{setup}.slangp", values))
                        with self.assertRaisesRegex(mister_filters.TableError,
                                                    rf"^Living room\.slangp: no {name} in the file"):
                            mister_filters.saved_files(path)
        # All of them at once: such a file of a preset saved with no change of its own has none.
        path = self.save(exported("crt/crt-geom.slangp", {}))
        self.refused("no SHARPER, scanline_weight, DOTMASK in the file, .* export the preset again, or add a line",
                     "--preset", path, "--folder", self.out)

    def test_files_and_folders_it_refuses(self):
        text = exported("crt/crt-geom.slangp", recommended("crt-geom-sharp"))
        path, own = self.save(text), mister_filters.FOLDER
        other = self.temp / "Living room.txt"
        other.write_text(text, encoding="ascii")
        link = self.temp / "link"
        link.symlink_to(own, target_is_directory=True)
        self.refused("--preset needs --folder", "--preset", path)
        for folder in (own, own / "Filters", own / "Filters/..", link):
            self.refused("is the folder of the port's own filters", "--preset", path, "--folder", folder)
        self.refused("--check: not allowed with argument --preset", "--preset", path, "--check", "--folder", self.out)
        self.refused("Living room.txt: not a file that Export slang preset", "--preset", other, "--folder", self.out)
        self.refused("No such file", "--preset", self.temp / "gone.slangp", "--folder", self.out)
        self.refused("File exists|Not a directory", "--preset", path, "--folder", other)


if __name__ == "__main__":
    if not unittest.main(exit=False).result.wasSuccessful():
        sys.exit(1)
    print("test_mister_filters: ok")
