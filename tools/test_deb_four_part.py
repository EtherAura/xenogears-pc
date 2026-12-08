"""Stage synthetic inputs through the shared Debian, Arch and Gentoo install rules."""

import io
import re
import shlex
import subprocess
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

import check_deb_package as deb


BASE_SCHEMAS = {"xenogears.xgschema", "xenogears-enhanced.xgschema"}
JP_SCHEMAS = {"xenogears-jp.xgschema", "xenogears-enhanced-jp.xgschema"}
SCHEMA_DIR = Path("usr/share/xenogears-pc")
ARCH_RECIPE = deb.ROOT / "tools/publish/repo-port/packaging/PKGBUILD.in"


class DebianInstallTest(unittest.TestCase):
    def stage(self, version, both_releases, schemas="ON"):
        files, build = self.stage_install(version, both_releases, schemas)
        exe, need = deb.expected_files(build)
        self.assertEqual(exe, "usr/bin/xenogears")
        return files, need

    def stage_install(self, version, both_releases, schemas="ON", kind="deb", engine="both"):
        scratch = self.enterContext(tempfile.TemporaryDirectory(prefix="test-deb-", dir=deb.ROOT))
        source = Path(scratch)
        build = source / "build"
        stage = source / "stage"
        (source / "CMakeLists.txt").write_text(f"""\
cmake_minimum_required(VERSION 3.16)
project(DebianInstallFixture LANGUAGES C)
file(WRITE "${{CMAKE_BINARY_DIR}}/placeholder.c" "int main(void) {{ return 0; }}")
add_executable(xenogears "${{CMAKE_BINARY_DIR}}/placeholder.c")
set(XG_STATE_SCHEMA_FILE xenogears.xgschema)
set(XG_OTHER_STATE_SCHEMA_FILE xenogears-enhanced.xgschema)
set(XG_IMGUI_DIR "${{CMAKE_CURRENT_SOURCE_DIR}}/imgui")
include("{(deb.ROOT / "port/cmake/deb.cmake").as_posix()}")
""")
        for name in ("COPYING", "third_party/jukebox-font/LICENSE.txt", "third_party/libchdr/LICENSES.txt",
                     "imgui/LICENSE.txt", "cmake/xenogears.desktop", "cmake/xenogears.svg"):
            path = source / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("synthetic input\n")
        self.cmake("-S", source, "-B", build, "-G", "Ninja", f"-DXG_VERSION:STRING={version}",
                   f"-DXG_ENGINE:STRING={engine}", f"-DXG_BOTH_RELEASES:BOOL={both_releases}",
                   f"-DXG_STATE_SCHEMA:BOOL={schemas}", f"-DXG_INSTALL_KIND:STRING={kind}")
        for name in BASE_SCHEMAS | JP_SCHEMAS | {"xenogears"}:
            (build / name).write_text("synthetic build output\n")
        self.cmake("--install", build, "--prefix", stage / "usr")
        files = {p.relative_to(stage).as_posix() for p in stage.rglob("*") if not p.is_dir()}
        return files, build

    def cmake(self, *args):
        result = subprocess.run(["cmake", *args], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def failures(self, files, need):
        checks = deb.Checks()
        with patch.object(deb, "check", checks), redirect_stdout(io.StringIO()):
            deb.plan_check(files, need, need, "staged Debian manifest")
        return checks.failures

    def test_four_part_manifest(self):
        files, need = self.stage("US", "ON")
        schemas = {(SCHEMA_DIR / name).as_posix() for name in BASE_SCHEMAS | JP_SCHEMAS}
        self.assertEqual({file for file in files if file.endswith(".xgschema")}, schemas)
        self.assertEqual(self.failures(files, need), [])
        for name in sorted(JP_SCHEMAS):
            with self.subTest(missing=name):
                path = (SCHEMA_DIR / name).as_posix()
                failures = self.failures(files - {path}, need)
                self.assertEqual(len(failures), 1)
                self.assertIn(path, failures[0])
        jp_schema = (SCHEMA_DIR / "xenogears-jp.xgschema").as_posix()
        misplaced = "usr/bin/xenogears-jp.xgschema"
        failures = self.failures((files - {jp_schema}) | {misplaced}, need)
        self.assertEqual(len(failures), 2)
        self.assertIn(jp_schema, failures[0])
        self.assertIn(misplaced, failures[1])
        extra = "usr/bin/xenogears-enhanced"
        failures = self.failures(files | {extra}, need)
        self.assertEqual(len(failures), 1)
        self.assertIn(extra, failures[0])

    def test_single_region_manifests(self):
        schemas = {(SCHEMA_DIR / name).as_posix() for name in BASE_SCHEMAS}
        for version in ("US", "JP"):
            with self.subTest(version=version):
                files, need = self.stage(version, "OFF")
                self.assertEqual({file for file in files if file.endswith(".xgschema")}, schemas)
                self.assertEqual(self.failures(files, need), [])

    def test_four_part_schemas_off(self):
        files, need = self.stage("US", "ON", schemas="OFF")
        self.assertFalse(any(file.endswith(".xgschema") for file in files))
        self.assertEqual(self.failures(files, need), [])

    def test_arch_install(self):
        self.check_install("arch")

    def test_arch_recipe_prepare(self):
        jp_tables = (
            "port/link-tables/jp/asm-layout.json",
            "port/link-tables/jp/original-linux-x86_64/facts.json",
            "port/link-tables/jp/enhanced-linux-x86_64/facts.json",
        )
        cases = (
            ("missing US", (), (), "asm/us"),
            ("missing JP", ("us",), (), "asm/jp"),
            ("both splits", ("us", "jp"), (), None),
            ("incomplete JP tables", ("us",), jp_tables[:-1], "asm/jp"),
            ("JP tables", ("us",), jp_tables, None),
        )
        for name, splits, tables, missing in cases:
            with self.subTest(name=name):
                with tempfile.TemporaryDirectory(prefix="test-arch-prepare-", dir=deb.ROOT) as scratch:
                    source = Path(scratch) / "xenogears-pc-fixture"
                    source.mkdir()
                    for region in splits:
                        (source / "asm" / region).mkdir(parents=True)
                    for table in tables:
                        path = source / table
                        path.parent.mkdir(parents=True, exist_ok=True)
                        path.write_text("{}\n")
                    result = subprocess.run(
                        ["bash", "-ec", """
error() { printf '%s\\n' "$*" >&2; }
plain() { printf '%s\\n' "$*" >&2; }
. "$1"
pkgver=fixture
prepare
""", "arch-prepare", str(ARCH_RECIPE)],
                        cwd=scratch, capture_output=True, text=True,
                    )
                if missing:
                    self.assertEqual(result.returncode, 1, result.stderr)
                    self.assertIn(missing, result.stderr)
                    if missing == "asm/jp":
                        self.assertIn("Missing JP link inputs", result.stderr)
                else:
                    self.assertEqual(result.returncode, 0, result.stderr)

    def test_arch_recipe_four_part_install(self):
        recipe = ARCH_RECIPE.read_text().replace("\\\n", " ")
        configure = re.findall(r"^[ \t]*cmake -S port .*?$", recipe, re.MULTILINE)
        self.assertEqual(len(configure), 1, "expected one Arch CMake configure command")
        options = {}
        for arg in shlex.split(configure[0], comments=True):
            if arg.startswith("-D"):
                key, _, value = arg[2:].partition("=")
                options[key.split(":", 1)[0]] = value

        self.assertEqual(options.get("XG_BOTH_RELEASES"), "ON")
        self.assertEqual(options.get("XG_VERSION"), "US")
        self.assertEqual(options.get("XG_ENGINE"), "both")
        self.assertEqual(options.get("XG_STATE_SCHEMA"), "ON")
        self.assertEqual(options.get("XG_INSTALL_KIND"), "arch")
        files, _ = self.stage_install(options["XG_VERSION"], options["XG_BOTH_RELEASES"],
                                      schemas=options["XG_STATE_SCHEMA"],
                                      kind=options["XG_INSTALL_KIND"], engine=options["XG_ENGINE"])
        self.assertEqual({file for file in files if file.startswith("usr/bin/")},
                         {"usr/bin/xenogears"})
        schemas = {(SCHEMA_DIR / name).as_posix() for name in BASE_SCHEMAS | JP_SCHEMAS}
        self.assertEqual({file for file in files if file.endswith(".xgschema")}, schemas)

    def test_gentoo_install(self):
        self.check_install("gentoo")

    def check_install(self, kind):
        cases = (
            ("ON", "ON", BASE_SCHEMAS | JP_SCHEMAS),
            ("OFF", "ON", BASE_SCHEMAS),
            ("ON", "OFF", set()),
        )
        for both_releases, schema_flag, expected_names in cases:
            with self.subTest(both_releases=both_releases, schemas=schema_flag):
                files, _ = self.stage_install("US", both_releases, schemas=schema_flag, kind=kind)
                self.assertEqual({file for file in files if file.startswith("usr/bin/")},
                                 {"usr/bin/xenogears"})
                schemas = {(SCHEMA_DIR / name).as_posix() for name in expected_names}
                self.assertEqual({file for file in files if file.endswith(".xgschema")}, schemas)

    def test_alternative_bool_spellings(self):
        cases = (
            ("TRUE", "1", BASE_SCHEMAS | JP_SCHEMAS),
            ("1", "TRUE", BASE_SCHEMAS | JP_SCHEMAS),
            ("0", "TRUE", BASE_SCHEMAS),
            ("FALSE", "TRUE", BASE_SCHEMAS),
            ("TRUE", "0", set()),
            ("TRUE", "FALSE", set()),
        )
        for both_releases, schema_flag, expected_names in cases:
            with self.subTest(both_releases=both_releases, schemas=schema_flag):
                files, need = self.stage("US", both_releases, schemas=schema_flag)
                schemas = {(SCHEMA_DIR / name).as_posix() for name in expected_names}
                self.assertEqual({file for file in files if file.endswith(".xgschema")}, schemas)
                with self.subTest(manifest="complete"):
                    self.assertEqual(self.failures(files, need), [])
                if expected_names & JP_SCHEMAS:
                    jp_schema = (SCHEMA_DIR / "xenogears-jp.xgschema").as_posix()
                    with self.subTest(missing=jp_schema):
                        failures = self.failures(files - {jp_schema}, need)
                        self.assertEqual(len(failures), 1)
                        self.assertIn("required state schemas", failures[0])
                        self.assertIn(jp_schema, failures[0])


if __name__ == "__main__":
    unittest.main()
