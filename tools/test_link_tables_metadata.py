#!/usr/bin/env python3
"""Gathering builds' link tables (tools/link_tables.py): one layout per region with every build's
zero answers, each configuration's own files, the retail-byte scan before anything is written,
and what is refused (a build without tables, two builds of one configuration, layouts of
different PS1 splits, answers that contradict, a table holding retail bytes). Synthetic regions
and tables only: no disc, no retail bytes."""
import contextlib
import io
import json
import shutil
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
import link_tables  # noqa: E402
import pc_link  # noqa: E402
from test_check_link_tables import Region  # noqa: E402

A = 0x80020000


def layout(ver: str, zero=(), nonzero=()) -> dict:
    return {"format": pc_link.ASM_LAYOUT_FORMAT, "version": pc_link.ASM_LAYOUT_VERSION, "region": ver,
            "boot": f"SYNTH_{ver.upper()}.00",
            "modules": {"main": {"deltas": [-0x7FFF0000], "spans": [[A, A + 0x40]], "ends": [], "refs": [[A + 0x10, "D_x", 0]],
                                 "labels": [["D_a", A], ["D_x", A + 0x20]],
                                 "zero": sorted(map(list, zero)), "nonzero": sorted(map(list, nonzero))}}}


class Gather(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        self.root = self.dir / "ref"
        self.us = Region(self.root, "us", 100)
        self.jp = Region(self.root, "jp", 200)
        self.dest = self.dir / "checkout" / "port" / "link-tables"
        self.dest.mkdir(parents=True)
        self.patch = mock.patch.object(pc_link, "ROOT", self.root)
        self.patch.start()

    def tearDown(self):
        self.patch.stop()
        self.tmp.cleanup()

    def build(self, name: str, ver: str, config: str, doc: dict, facts: bytes = b'{"facts": 1}\n') -> Path:
        build = self.dir / name
        tables = build / "link-tables"
        (tables / "srcdata").mkdir(parents=True)
        (tables / "config.txt").write_text(f"{ver} {config}\n")
        (tables / "facts.json").write_bytes(facts)
        (tables / "ps1-objects.json").write_text('{"ps1": 1}\n')
        (tables / "asm-layout.json").write_text(json.dumps(doc))
        for module in ("main", "ovl"):
            (tables / "srcdata" / f"{module}.json").write_text(json.dumps(
                {"module": module, "objects": [{"name": "a.c.o", "sections": []}, {"name": "b.c.o", "sections": []}]}, indent=1))
        return build

    def files(self) -> list[str]:
        return sorted(str(p.relative_to(self.dest)) for p in self.dest.rglob("*") if p.is_file())

    def both(self, name: str, ver: str, platform: str, own: dict, other: dict) -> Path:
        """A build of the executable with both engines (port/CMakeLists.txt XG_ENGINE=both): the Original's
        tables in it, the Enhanced's in the build of that engine inside it, each with its own CMake cache."""
        build = self.build(name, ver, f"original-{platform}", own)
        (build / "CMakeCache.txt").write_text("CMAKE_BUILD_TYPE:STRING=Release\nXG_ENGINE:STRING=both\n")
        inside = self.build(f"{name}/enhanced", ver, f"enhanced-{platform}", other)
        (inside / "CMakeCache.txt").write_text("XG_ENGINE:STRING=enhanced\nXG_ENGINE_PART:BOOL=ON\n")
        return build

    def test_a_build_of_both_engines_gives_both_of_its_sets(self):
        """Given the one build folder: the Original's tables from it and the Enhanced's from enhanced/ inside it,
        each as its own configuration, their answers in the region's one layout."""
        linux = self.both("linux", "us", "linux-x86_64", layout("us", [(A, 8)], [(A + 0x20, 4)]),
                          layout("us", [(A, 8), (A + 0x30, 4)], [(A + 0x24, 4)]))
        for part in (linux, linux / "enhanced"):  # as packaging/build_release.py records the one executable in both
            (part / "link-tables" / "executable.json").write_text('{"file": "bin/xenogears"}\n')
        windows = self.both("windows", "us", "windows-x86_64", layout("us", [(A, 8)]), layout("us", [(A + 0x38, 4)]))
        report = link_tables.gather([linux, windows], self.dest, False)
        per = ["facts.json", "ps1-objects.json", "srcdata/main.json", "srcdata/ovl.json"]
        configs = [f"{engine}-{platform}" for platform in ("linux-x86_64", "windows-x86_64")
                   for engine in ("original", "enhanced")]
        self.assertEqual(self.files(), sorted(
            ["us/asm-layout.json"] + [f"us/{c}/{f}" for c in configs for f in per]
            + [f"us/{engine}-linux-x86_64/executable.json" for engine in ("original", "enhanced")]))
        main = json.loads((self.dest / "us" / "asm-layout.json").read_text())["modules"]["main"]
        self.assertEqual(main["zero"], [[A, 8], [A + 0x30, 4], [A + 0x38, 4]])
        self.assertEqual(main["nonzero"], [[A + 0x20, 4], [A + 0x24, 4]])
        self.assertIn("us: asm-layout.json from 4 layouts, 5 answers", report)
        for config in configs:
            self.assertTrue(any(line.startswith(f"us {config}: facts, 2 source data plans") for line in report), config)

    def four(self, name: str, platform: str = "linux-x86_64", both_releases: str | None = "BOOL=ON",
             jp: tuple[str, str] = ("jp", "original"), jp_enhanced: tuple[str, str] = ("jp", "enhanced"),
             jp_platform: str | None = None, jp_facts: bytes = b'{"facts": 1}\n') -> Path:
        """The US build of the executable of four parts (XG_ENGINE=both, XG_BOTH_RELEASES): the US Original's
        tables in it, the US Enhanced's in enhanced/, the Japanese Original's in jp/ and the Japanese Enhanced's
        in jp-enhanced/. both_releases is the cache entry's type=value (None: no entry); jp and jp_enhanced are
        what the parts' config.txt say (region, engine)."""
        build = self.both(name, "us", platform, layout("us", [(A, 8)], [(A + 0x20, 4)]), layout("us", [(A + 0x30, 4)]))
        cache = "CMAKE_BUILD_TYPE:STRING=Release\nXG_VERSION:STRING=US\nXG_ENGINE:STRING=both\n"
        if both_releases is not None:
            cache += f"XG_BOTH_RELEASES:{both_releases}\n"
        (build / "CMakeCache.txt").write_text(cache)
        for folder, (ver, engine), zero, facts in (("jp", jp, [(A, 4)], jp_facts),
                                                   ("jp-enhanced", jp_enhanced, [(A + 0x38, 4)], b'{"facts": 2}\n')):
            part = self.build(f"{name}/{folder}", ver, f"{engine}-{jp_platform or platform}", layout(ver, zero), facts)
            (part / "CMakeCache.txt").write_text(f"XG_VERSION:STRING=JP\nXG_ENGINE:STRING={engine}\n"
                                                 "XG_ENGINE_PART:BOOL=ON\n")
        return build

    def test_a_build_of_both_releases_gives_all_four_sets(self):
        """The four-part build gives the US release's Original and Enhanced and the Japanese release's from jp/
        and jp-enhanced/: each region's pair under its own folder, each region's layout of its own answers only,
        each region checked against its own images."""
        report = link_tables.gather([self.four("four")], self.dest, False)
        per = ["facts.json", "ps1-objects.json", "srcdata/main.json", "srcdata/ovl.json"]
        configs = ("original-linux-x86_64", "enhanced-linux-x86_64")
        self.assertEqual(self.files(), sorted(
            ["us/asm-layout.json", "jp/asm-layout.json"]
            + [f"{ver}/{c}/{f}" for ver in ("us", "jp") for c in configs for f in per]))
        us = json.loads((self.dest / "us" / "asm-layout.json").read_text())
        jp = json.loads((self.dest / "jp" / "asm-layout.json").read_text())
        self.assertEqual((us["region"], jp["region"]), ("us", "jp"))
        self.assertEqual(us["modules"]["main"]["zero"], [[A, 8], [A + 0x30, 4]])
        self.assertEqual(us["modules"]["main"]["nonzero"], [[A + 0x20, 4]])
        self.assertEqual(jp["modules"]["main"]["zero"], [[A, 4], [A + 0x38, 4]])
        self.assertEqual(jp["modules"]["main"]["nonzero"], [])
        self.assertEqual((self.dest / "jp" / "enhanced-linux-x86_64" / "facts.json").read_bytes(), b'{"facts": 2}\n')
        self.assertIn("us: asm-layout.json from 2 layouts, 3 answers", report)
        self.assertIn("jp: asm-layout.json from 2 layouts, 2 answers", report)
        for ver in ("us", "jp"):
            for config in configs:
                self.assertTrue(any(line.startswith(f"{ver} {config}: facts, 2 source data plans") for line in report))
            self.assertTrue(any(line.startswith(f"{ver}: 9 files, no run of 16 retail bytes") for line in report), ver)
        # Each of the build's four parts is one configuration: one given beside it is refused as a duplicate.
        with self.assertRaises(link_tables.TablesError) as cm:
            link_tables.gather([self.dir / "four", self.dir / "four" / "jp-enhanced"], self.dest, False)
        self.assertIn("are both jp enhanced-linux-x86_64", str(cm.exception))

    def test_both_releases_follows_the_cmake_option(self):
        """Only a cache entry CMake's if() reads as true asks for jp/ and jp-enhanced/: an entry switched off, or
        none, leaves the (stale) Japanese parts' folders alone and gives the US pair."""
        for value in ("BOOL=OFF", "BOOL=FALSE", "BOOL=0", "BOOL=no", "STRING=", "BOOL=XG_BOTH_RELEASES-NOTFOUND", None):
            with self.subTest(value=value):
                build = self.four(f"off-{len(list(self.dir.iterdir()))}", both_releases=value)
                sets = link_tables.table_sets(build)
                self.assertEqual([(ver, config) for ver, config, _ in sets],
                                 [("us", "original-linux-x86_64"), ("us", "enhanced-linux-x86_64")])
        for value in ("BOOL=ON", "BOOL=1", "BOOL=TRUE", "BOOL=yes", "UNINITIALIZED=On"):
            with self.subTest(value=value):
                build = self.four(f"on-{len(list(self.dir.iterdir()))}", both_releases=value)
                self.assertEqual([(ver, config) for ver, config, _ in link_tables.table_sets(build)],
                                 [("us", "original-linux-x86_64"), ("us", "enhanced-linux-x86_64"),
                                  ("jp", "original-linux-x86_64"), ("jp", "enhanced-linux-x86_64")])
        # A build of one engine never looks for the parts, whatever the option says.
        one = self.build("one", "us", "original-linux-x86_64", layout("us", [(A, 8)]))
        (one / "CMakeCache.txt").write_text("XG_ENGINE:STRING=original\nXG_BOTH_RELEASES:BOOL=ON\n")
        self.build("one/jp", "jp", "original-linux-x86_64", layout("jp", [(A, 4)]))
        self.assertEqual([(v, c) for v, c, _ in link_tables.table_sets(one)], [("us", "original-linux-x86_64")])

    def test_a_build_of_both_releases_without_its_japanese_parts_is_refused(self):
        """A missing, unlinked or wrongly labelled Japanese part, or retail bytes in one, is refused before the
        destination is touched: what it held stays as it was."""
        old = {"us/asm-layout.json": "old us\n", "jp/asm-layout.json": "old jp\n",
               "jp/original-linux-x86_64/facts.json": "old facts\n"}
        for rel, text in old.items():
            (self.dest / rel).parent.mkdir(parents=True, exist_ok=True)
            (self.dest / rel).write_text(text)

        def without(name, folder, file="config.txt"):
            build = self.four(name)
            if file is None:
                shutil.rmtree(build / folder)
            else:
                (build / folder / "link-tables" / file).unlink()
            return build

        jp_build = self.four("jpouter")
        (jp_build / "link-tables" / "config.txt").write_text("jp original-linux-x86_64\n")
        (jp_build / "enhanced" / "link-tables" / "config.txt").write_text("jp enhanced-linux-x86_64\n")
        cases = [
            ("no jp/", without("nojp", "jp", None),
             "without its Japanese Original's tables: " + f"{self.dir / 'nojp' / 'jp'}: no link tables"),
            ("no jp-enhanced/ tables", without("nojpe", "jp-enhanced"),
             "without its Japanese Enhanced's tables: " + f"{self.dir / 'nojpe' / 'jp-enhanced'}: no link tables"),
            ("jp/ not linked", without("unlinked", "jp", "facts.json"), "jp: facts.json is missing"),
            ("jp/ holds US tables", self.four("usjp", jp=("us", "original")),
             "the tables of its jp/ are us original-linux-x86_64, not jp original-linux-x86_64"),
            ("jp/ holds the Enhanced's", self.four("swapped", jp=("jp", "enhanced")),
             "the tables of its jp/ are jp enhanced-linux-x86_64, not jp original-linux-x86_64"),
            ("jp-enhanced/ holds the Original's", self.four("swapped2", jp_enhanced=("jp", "original")),
             "the tables of its jp-enhanced/ are jp original-linux-x86_64, not jp enhanced-linux-x86_64"),
            ("the parts of another platform", self.four("platform", jp_platform="windows-x86_64"),
             "the tables of its jp/ are jp original-windows-x86_64, not jp original-linux-x86_64"),
            ("the build around the parts is not the US one", jp_build,
             "a build of both releases (XG_BOTH_RELEASES), but its tables are jp original-linux-x86_64"),
            ("retail bytes in a Japanese part", self.four("retail", jp_facts=b'{"x": "' + self.jp.main[:24] + b'"}'),
             "jp: retail bytes in jp/original-linux-x86_64/facts.json"),
        ]
        for what, build, message in cases:
            with self.subTest(what=what), self.assertRaises(link_tables.TablesError) as cm:
                link_tables.gather([build], self.dest, False)
            self.assertIn(message, str(cm.exception), what)
            self.assertEqual(self.files(), sorted(old), what)
            for rel, text in old.items():
                self.assertEqual((self.dest / rel).read_text(), text, what)
            self.assertEqual([p.name for p in self.dest.parent.iterdir()], ["link-tables"], what)  # no scratch left

    def test_a_build_of_one_engine_gives_its_one_set(self):
        """Only a cache that says both asks for the build inside: a build of one engine with a folder named
        enhanced, the Enhanced half of a build of both given by itself, and a folder of tables without a cache
        (what packaging/build-windows-zip.sh --tables-out writes per engine) each give their own set."""
        original = self.build("original", "us", "original-linux-x86_64", layout("us", [(A, 8)]))
        (original / "CMakeCache.txt").write_text("XG_ENGINE:STRING=original\n")
        self.build("original/enhanced", "us", "enhanced-linux-x86_64", layout("us", [(A + 0x30, 4)]))  # not this build's
        link_tables.gather([original], self.dest, False)
        self.assertEqual({f.split("/")[1] for f in self.files()}, {"asm-layout.json", "original-linux-x86_64"})
        half = self.both("b", "us", "windows-x86_64", layout("us", [(A, 8)]), layout("us", [(A + 0x30, 4)])) / "enhanced"
        link_tables.gather([half], self.dest, False)
        self.assertEqual({f.split("/")[1] for f in self.files()},
                         {"asm-layout.json", "original-linux-x86_64", "enhanced-windows-x86_64"})
        bare = [self.build(f"out/{engine}", "jp", f"{engine}-windows-x86_64", layout("jp", [(A, 4)]))
                for engine in ("original", "enhanced")]
        link_tables.gather(bare, self.dest, False)
        self.assertEqual({f.split("/")[1] for f in self.files() if f.startswith("jp/")},
                         {"asm-layout.json", "original-windows-x86_64", "enhanced-windows-x86_64"})

    def test_a_build_of_both_engines_without_both_sets_is_refused(self):
        def both(name, ver="us", other_ver=None, own="original-linux-x86_64", other="enhanced-linux-x86_64"):
            build = self.build(name, ver, own, layout(ver, [(A, 8)]))
            (build / "CMakeCache.txt").write_text("XG_ENGINE:STRING=both\n")
            self.build(f"{name}/enhanced", other_ver or ver, other, layout(other_ver or ver, [(A, 8)]))
            return build

        no_half = both("nohalf")
        (no_half / "enhanced" / "link-tables" / "config.txt").unlink()
        unlinked = both("unlinked")
        (unlinked / "enhanced" / "link-tables" / "facts.json").unlink()
        given_twice = both("twice")
        cases = [
            ("no Enhanced tables", [no_half], f"{no_half / 'enhanced'}: no link tables"),
            ("the Enhanced half not linked", [unlinked], f"{unlinked / 'enhanced'}: facts.json is missing"),
            ("the half of another platform", [both("platform", other="enhanced-windows-x86_64")],
             "a build of both engines, but its tables are us original-linux-x86_64 and those of its enhanced/ us "
             "enhanced-windows-x86_64"),
            ("the half of another region", [both("region", other_ver="jp")], "those of its enhanced/ jp enhanced-linux"),
            ("two Original sets", [both("same", other="original-linux-x86_64")], "those of its enhanced/ us original-"),
            ("the Enhanced's where the Original's belong", [both("swapped", own="enhanced-linux-x86_64")],
             "its tables are us enhanced-linux-x86_64"),
            ("the build and its half both given", [given_twice, given_twice / "enhanced"],
             f"{given_twice / 'enhanced'} and {given_twice / 'enhanced'} are both us enhanced-linux-x86_64"),
        ]
        for what, builds, message in cases:
            with self.subTest(what=what), self.assertRaises(link_tables.TablesError) as cm:
                link_tables.gather(builds, self.dest, False)
            self.assertIn(message, str(cm.exception), what)
            self.assertEqual(self.files(), [], what)
            self.assertEqual([p.name for p in self.dest.parent.iterdir()], ["link-tables"], what)  # no scratch left

    def test_one_layout_per_region_and_each_builds_own_files(self):
        builds = [self.build("b1", "us", "original-linux-x86_64", layout("us", [(A, 8)], [(A + 0x20, 4)])),
                  self.build("b2", "us", "enhanced-linux-x86_64", layout("us", [(A, 8), (A + 0x30, 4)], [(A + 0x24, 4)])),
                  self.build("b3", "jp", "original-linux-x86_64", layout("jp", [(A, 4)]))]
        report = link_tables.gather(builds, self.dest, False)
        per = ["facts.json", "ps1-objects.json", "srcdata/main.json", "srcdata/ovl.json"]
        self.assertEqual(self.files(), sorted(
            ["us/asm-layout.json", "jp/asm-layout.json"]
            + [f"us/{c}/{f}" for c in ("original-linux-x86_64", "enhanced-linux-x86_64") for f in per]
            + [f"jp/original-linux-x86_64/{f}" for f in per]))
        main = json.loads((self.dest / "us" / "asm-layout.json").read_text())["modules"]["main"]
        self.assertEqual(main["zero"], [[A, 8], [A + 0x30, 4]])
        self.assertEqual(main["nonzero"], [[A + 0x20, 4], [A + 0x24, 4]])
        self.assertEqual(json.loads((self.dest / "jp" / "asm-layout.json").read_text())["modules"]["main"]["zero"], [[A, 4]])
        plan = (self.dest / "us" / "original-linux-x86_64" / "srcdata" / "main.json").read_text()
        self.assertEqual(plan.count("\n"), 2)  # one line per object
        self.assertEqual(json.loads(plan)["module"], "main")
        self.assertIn("us: asm-layout.json from 2 layouts, 4 answers", report)
        self.assertTrue(any("no run of 16 retail bytes" in line for line in report))

    def test_optional_files_go_where_a_build_has_them(self):
        """A release builder's tables: no PS1 object facts, the compiler and the executable recorded."""
        release = self.build("b1", "us", "original-linux-x86_64", layout("us", [(A, 8)]))
        (release / "link-tables" / "ps1-objects.json").unlink()
        (release / "link-tables" / "compiler.txt").write_text("GNU 15.2.0\n")
        (release / "link-tables" / "executable.json").write_text('{"sha256": "00"}\n')
        plain = self.build("b2", "us", "enhanced-linux-x86_64", layout("us", [(A, 8)]))
        report = link_tables.gather([release, plain], self.dest, False)
        self.assertEqual([f for f in self.files() if "srcdata" not in f], [
            "us/asm-layout.json", "us/enhanced-linux-x86_64/facts.json", "us/enhanced-linux-x86_64/ps1-objects.json",
            "us/original-linux-x86_64/compiler.txt", "us/original-linux-x86_64/executable.json",
            "us/original-linux-x86_64/facts.json"])
        self.assertIn("us original-linux-x86_64: facts, 2 source data plans, compiler.txt, executable.json", report)
        self.assertIn("us enhanced-linux-x86_64: facts, 2 source data plans, ps1-objects.json", report)

    def test_keep_adds_to_the_layout_in_place(self):
        link_tables.gather([self.build("b1", "us", "original-linux-x86_64", layout("us", [(A, 8)]))], self.dest, False)
        other = [self.build("b2", "us", "original-windows-x86_64", layout("us", [(A + 0x30, 4)]))]
        link_tables.gather(other, self.dest, True)
        zero = lambda: json.loads((self.dest / "us" / "asm-layout.json").read_text())["modules"]["main"]["zero"]  # noqa: E731
        self.assertEqual(zero(), [[A, 8], [A + 0x30, 4]])
        self.assertTrue((self.dest / "us" / "original-linux-x86_64" / "facts.json").is_file())  # left as it was
        link_tables.gather(other, self.dest, False)
        self.assertEqual(zero(), [[A + 0x30, 4]])

    def test_refused_and_nothing_written(self):
        good = self.build("good", "us", "original-linux-x86_64", layout("us", [(A, 8)]))
        retail = self.build("retail", "us", "enhanced-linux-x86_64", layout("us"), b'{"x": "' + self.us.main[:24] + b'"}')
        other_split = layout("us")
        other_split["modules"]["main"]["spans"] = [[A, A + 0x44]]
        untouched = self.dir / "untouched"
        untouched.mkdir()
        unlinked = self.build("unlinked", "us", "enhanced-linux-x86_64", layout("us"))
        (unlinked / "link-tables" / "facts.json").unlink()
        no_plans = self.build("noplans", "us", "enhanced-linux-x86_64", layout("us"))
        for plan in (no_plans / "link-tables" / "srcdata").iterdir():
            plan.unlink()
        cases = [
            ("retail bytes", [good, retail], link_tables.TablesError, "retail bytes in us/enhanced-linux-x86_64/facts.json"),
            ("no tables", [good, untouched], link_tables.TablesError, "XG_WRITE_LINK_TABLES"),
            ("not linked", [good, unlinked], link_tables.TablesError, "facts.json is missing"),
            ("no plans", [good, no_plans], link_tables.TablesError, "no source data plans"),
            ("one configuration twice", [good, self.build("twice", "us", "original-linux-x86_64", layout("us"))],
             link_tables.TablesError, "are both us original-linux-x86_64"),
            ("another split", [good, self.build("split", "us", "enhanced-linux-x86_64", other_split)],
             pc_link.AsmLayoutError, "spans differ between the layouts"),
            ("contradiction", [good, self.build("contra", "us", "enhanced-linux-x86_64", layout("us", (), [(A + 4, 4)]))],
             pc_link.AsmLayoutError, "not zero inside"),
            ("another region's layout", [self.build("wrong", "us", "enhanced-linux-x86_64", layout("jp"))],
             pc_link.AsmLayoutError, "region"),
        ]
        for what, builds, error, message in cases:
            with self.subTest(what=what), self.assertRaises(error) as cm:
                link_tables.gather(builds, self.dest, False)
            self.assertIn(message, str(cm.exception), what)
            self.assertEqual(self.files(), [], what)
            self.assertEqual([p.name for p in self.dest.parent.iterdir()], ["link-tables"], what)  # no scratch left

    def test_cli(self):
        build = self.build("b1", "us", "original-linux-x86_64", layout("us", [(A, 8)]))
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            self.assertEqual(link_tables.main([str(build), "--dest", str(self.dest)]), 0)
            self.assertEqual(link_tables.main([str(self.dir / "untouched"), "--dest", str(self.dest)]), 1)
        self.assertIn("no run of 16 retail bytes", out.getvalue())
        self.assertIn("no link tables", err.getvalue())


if __name__ == "__main__":
    unittest.main()
