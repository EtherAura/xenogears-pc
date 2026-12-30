#!/usr/bin/env python3
"""tools/build_android.sh's 16 KB alignment wiring (xg-6gm), offline, on fixture APKs.

    python tools/test_android_alignment_flow.py --ver us
    python tools/test_android_alignment_flow.py --ver us --script OTHER.sh   # e.g. a pre-change copy

The parser, GNU tool, native audit and APK staging tests run temporary copies of the
checked-in builder with stand-ins. --script selects the source for the alignment checks,
which read its text and check its wiring in place
(the checker invoked on the selected variant's arm64-v8a APK, one APK per ABI
since xg-mrj.3.21's follow-up, after Gradle and before the release signature
check, readelf required, failure fatal; the variant's earlier APKs removed
before Gradle; the payload check, options and signing untouched), and only the new pieces are
taken out of it and run by bash on their own: the ABI test, check_alignment()
and the loop that calls it. They run on fixture APKs made here (AArch64
libraries linked by clang and ld.lld with an explicit -z max-page-size,
tools/test_android_alignment.py) and the host's llvm-readelf in the NDK's
place: fixtures, not a release APK, and no Android build. --ver only labels
the run: the wiring does not depend on the region.
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import test_android_alignment as base  # noqa: E402  (link_so, make_apk, synthetic_so)

SCRIPT = ROOT / "tools/build_android.sh"
TIMEOUT = 120
APK_GLOB = '"$apks"/*.apk'  # (apks="$OUT/gradle/app/outputs/apk/$VARIANT": Gradle runs once per ABI)
ARM64_GLOB = '"$OUT"/gradle/app/outputs/apk/"$VARIANT"/*arm64-v8a*.apk'
STALE_RM = 'rm -f ' + APK_GLOB
ABI_TEST = 'case " ${ABIS[*]} " in *" arm64-v8a "*) HAS_ARM64=1 ;; *) HAS_ARM64=0 ;; esac'
READELF_DEF = 'READELF="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-readelf"'
FUNC_RE = re.compile(r"^check_alignment\(\) \{\n(?:.*\n)*?^\}\n", re.M)
GUARD_RE = re.compile(r'^if \[ "\$HAS_ARM64" = 1 \]; then\n(?:.*\n)*?^fi\n', re.M)
LOOP_RE = re.compile(r'^    for (\w+) in ' + re.escape(ARM64_GLOB) + r'; do\n        check_alignment "\$\1"\n    done\n', re.M)
# What the script already did before the wiring: still there, unchanged.
PRESERVED = [
    '--abi) ABIS+=("$2"); shift ;;',
    '--region) REGIONS+=("$2"); shift ;;',
    '--release) VARIANT=release ;;',
    '--native-only) NATIVE_ONLY=1 ;;',
    '[ ${#ABIS[@]} -gt 0 ] || ABIS=(x86_64 arm64-v8a)',
    '[ ${#REGIONS[@]} -gt 0 ] || REGIONS=(us jp)',
    'for name in XG_ANDROID_KEYSTORE XG_ANDROID_KEY_ALIAS XG_ANDROID_KEYSTORE_PASSWORD XG_ANDROID_KEY_PASSWORD; do',
    '"$PY" tools/payloadcheck.py $DIST_CHECK --build "$b" --exe "$b/$lib"',
    '[ "$NATIVE_ONLY" = 1 ] && exit 0',
    'task=assemble${VARIANT^}',
    'apks="$OUT/gradle/app/outputs/apk/$VARIANT"',
    '-Pxg.sdlSource="$SDL3_SOURCE" -Pxg.jniLibs="$OUT/jniLibs" -Pxg.abis="$abi" -Pxg.buildRoot="$OUT/gradle" \\',
    'ls -l ' + APK_GLOB,
    'for apk in "$OUT"/gradle/app/outputs/apk/release/*.apk; do',
    'certs=$("$ANDROID_HOME/build-tools/36.1.0/apksigner" verify --verbose --print-certs "$apk")',
    "grep -E '^Verified using v[0-9]+ scheme' <<< \"$certs\" | grep true",
]


def line_of(text: str, needle: str) -> int:
    """The 0-based line of needle's first appearance, -1 when absent."""
    at = text.find(needle)
    return -1 if at < 0 else text.count("\n", 0, at)


def verify_wiring(text: str) -> list[str]:
    """Problems with the alignment wiring in a build_android.sh text; empty when it is right."""
    problems = []
    func = FUNC_RE.search(text)
    if not func:
        return ["no check_alignment() function: the APK's 16 KB LOAD alignment is never checked"]
    body = func.group(0)
    call = '"$PY" tools/check_android_alignment.py --apk "$1" --require-readelf --readelf "$READELF"'
    if f"    if ! {call}; then\n" not in body:
        problems.append(f"check_alignment() does not run `if ! {call}; then`")
    if "        exit 1\n" not in body:
        problems.append("check_alignment() does not exit 1 when the checker fails")
    for soft in ("|| true", "|| :", "exit 0", "return 0", "set +e"):
        if soft in body:
            problems.append(f"check_alignment() contains `{soft}`: a failure would pass")
    if READELF_DEF not in text:
        problems.append(f"READELF is not the NDK's llvm-readelf ({READELF_DEF})")
    if ABI_TEST not in text:
        problems.append("HAS_ARM64 is not derived from the selected ABIs")
    loop = LOOP_RE.search(text)
    if not loop:
        problems.append(f"no `for ... in {ARM64_GLOB}; do check_alignment` over the selected variant's arm64 APKs")
        return problems
    guard = GUARD_RE.search(text)
    if not guard or not (guard.start() < loop.start() and loop.end() <= guard.end()):
        problems.append('the APK loop is not directly under `if [ "$HAS_ARM64" = 1 ]; then` at the top level')
    elif "else\n" in guard.group(0) and "not run" not in guard.group(0).split("else\n", 1)[1]:
        problems.append("the no-arm64 branch does not say that the check is not run")
    if text.count("check_alignment ") != 1:
        problems.append("check_alignment is called other than once, from the APK loop")
    at_func, at_loop = text.count("\n", 0, func.start()), text.count("\n", 0, loop.start())
    at_gradle = line_of(text, '    "$task"\n')
    at_rm = line_of(text, STALE_RM + "\n")
    if at_rm < 0 or at_gradle < 0 or not at_rm < at_gradle:
        problems.append(f"the variant's earlier APKs are not removed before Gradle (`{STALE_RM}`)")
    at_ls = line_of(text, "ls -l " + APK_GLOB)
    at_native = line_of(text, '[ "$NATIVE_ONLY" = 1 ] && exit 0')
    at_sign = line_of(text, 'if [ "$VARIANT" = release ]; then\n    # The signature')
    if at_gradle < 0 or at_ls < 0 or at_sign < 0:
        problems.append("the Gradle call, its APK listing or the release signature check is missing")
    elif not (at_func < at_native < at_gradle < at_ls < at_loop < at_sign):
        problems.append(f"order is not check_alignment() < native-only exit < Gradle < ls < check < signature "
                        f"(lines {at_func}, {at_native}, {at_gradle}, {at_ls}, {at_loop}, {at_sign})")
    for keep in PRESERVED:
        if keep not in text:
            problems.append(f"no longer present: {keep}")
    return problems


def run_bash(script: str, *args: str, cwd: Path = ROOT, **env: str) -> subprocess.CompletedProcess:
    """bash -c on a snippet taken out of build_android.sh (never the whole script)."""
    full = {**os.environ, **env}
    return subprocess.run(["bash", "-c", "set -euo pipefail\n" + script, "snippet", *args], cwd=cwd, env=full,
                          capture_output=True, text=True, timeout=TIMEOUT)


class BuilderSource(unittest.TestCase):
    """Discovery uses the checked-in builder. The standalone runner can select a fixture."""

    script = SCRIPT

    @classmethod
    def setUpClass(cls):
        cls.text = cls.script.read_text()


class Wiring(BuilderSource):
    """The script as it stands, and narrow mutations of it that a check must catch."""

    def test_wiring(self):
        self.assertEqual(verify_wiring(self.text), [])

    def test_mutations_detected(self):
        problems = verify_wiring(self.text)
        self.assertEqual(problems, [], "missing enforcement: the mutations need a wired script")
        call = 'check_android_alignment.py --apk "$1" --require-readelf --readelf "$READELF"'
        mutations = {
            "not wired": ('        check_alignment "$built"\n', ""),
            "readelf optional": (call, 'check_android_alignment.py --apk "$1" --readelf "$READELF"'),
            "PATH readelf": (call, 'check_android_alignment.py --apk "$1" --require-readelf'),
            "failure ignored": ('        exit 1\n    fi\n}', '        true\n    fi\n}'),
            "or true": (f'{call}; then', f'{call} || true; then'),
            "hard-coded APK": ('check_alignment "$built"', 'check_alignment "$OUT/old.apk"'),
            "every APK checked": (ARM64_GLOB, APK_GLOB),
            "stale APKs kept": (STALE_RM + "\n", ""),
            "debug only": ('if [ "$HAS_ARM64" = 1 ]; then', 'if [ "$HAS_ARM64" = 1 ] && [ "$VARIANT" = debug ]; then'),
            "x86_64 guard": (ABI_TEST, 'HAS_ARM64=0'),
            "other readelf": (READELF_DEF, 'READELF=llvm-readelf'),
            "payload dropped": ('"$PY" tools/payloadcheck.py', ': tools/payloadcheck.py'),
            "signature dropped": ('| grep true', ''),
        }
        for name, (old, new) in mutations.items():
            with self.subTest(name):
                self.assertIn(old, self.text)
                self.assertNotEqual(verify_wiring(self.text.replace(old, new, 1)), [], name)
        # The check moved after the signature/digest handoff.
        guard = GUARD_RE.search(self.text).group(0)
        moved = self.text.replace(guard, "", 1).rstrip("\n") + "\n" + guard
        self.assertTrue(any("order" in p for p in verify_wiring(moved)), verify_wiring(moved))


class ArgumentParsing(unittest.TestCase):
    def assert_refused(self, args, diagnostic):
        with tempfile.TemporaryDirectory(prefix="xg-android-parser-", dir=ROOT) as tmp:
            builder = AndroidBuilder(Path(tmp))
            out = Path(builder.env["XG_ANDROID_OUT"])
            calls = builder.put("calls")
            record = """\
#!/usr/bin/env python3
import os
import sys
with open("calls", "a") as log:
    print(os.path.basename(sys.argv[0]), file=log)
"""
            for name in ("bin/cmake", "gradle", "sdk/build-tools/36.1.0/apksigner",
                         "tools/deps.py", "tools/payloadcheck.py", "tools/state_schema.py"):
                builder.put(name, record + "sys.exit(1)\n", executable=True)
            # Record even the first setup command, but let a regression reach CMake.
            for name in ("realpath", "mkdir", "rm"):
                builder.put(f"bin/{name}", record + f"os.execv({shutil.which(name)!r}, sys.argv)\n", executable=True)

            # A stale SDL3 install for the unsupported ABI, a reusable one for x86_64
            # so a bad region would reach the cleanup of staged libraries and schemas.
            builder.put(out / "sdl3-x86/.xg-stamp", "stale")
            builder.put(out / "sdl3-x86/lib/cmake/SDL3/SDL3Config.cmake")
            builder.put(out / "sdl3-x86/lib/libSDL3.so", "old SDL3")
            jni = out / "jniLibs/x86_64"
            schemas = out / "apk-assets/x86_64/schemas/x86_64"
            for lib in ("libSDL3.so", "libc++_shared.so", "libxgtest_gputest.so"):
                builder.put(jni / lib, "old " + lib)
            for game in ("us", "jp", "enhanced-us", "enhanced-jp"):
                builder.put(jni / f"libxenogears-{game}.so", "old library " + game)
                builder.put(schemas / f"libxenogears-{game}.xgschema", "old schema " + game)

            def snapshot():
                return {p.relative_to(out): p.read_bytes() if p.is_file() else None for p in out.rglob("*")}

            before = snapshot()
            # AndroidBuilder.run prepends --abi x86_64. Exercise the exact arguments here.
            result = subprocess.run(["bash", str(builder.script), *args], cwd=builder.root, env=builder.env,
                                    capture_output=True, text=True, timeout=TIMEOUT)
            self.assertEqual(result.returncode, 2, result.stdout + result.stderr + calls.read_text())
            self.assertEqual(result.stderr, f"build_android.sh: {diagnostic}\n")
            self.assertEqual(result.stdout, "")
            self.assertEqual(calls.read_text(), "")
            self.assertEqual(snapshot(), before)

    def test_missing_option_values_exit_before_setup(self):
        for option in ("--abi", "--region", "--engine", "--id-suffix", "--version-name", "--version-code"):
            with self.subTest(option=option):
                self.assert_refused((option,), f"{option} requires a value")

    def test_standalone_gpu_tests_are_debug_only(self):
        for mode in ("--gpu-tests=scene", "--gpu-tests=bench"):
            for option in ("--release", "--updater", "--updater-test"):
                with self.subTest(mode=mode, option=option):
                    # Check the mode conflict independently of release signing credentials.
                    self.assert_refused(("--native-only", mode, option),
                                        "--gpu-tests is a debug test build: not with --release or the updater")

    def test_unsupported_selections_exit_before_setup(self):
        for option, valid, invalid in (("--abi", "x86_64", "x86"), ("--region", "us", "eu")):
            for value in (invalid, ""):
                for prefix in ((), (option, valid)):
                    args = (*prefix, option, value)
                    with self.subTest(args=args):
                        self.assert_refused(args, f"unsupported {option} '{value}'")

    def test_unknown_option_exits_before_setup(self):
        bash = shutil.which("bash")
        dirname = shutil.which("dirname")
        self.assertIsNotNone(bash)
        self.assertIsNotNone(dirname)

        with tempfile.TemporaryDirectory(prefix="xg-android-parser-", dir=ROOT) as tmp:
            root = Path(tmp)
            builder = root / "tools/build_android.sh"
            builder.parent.mkdir()
            shutil.copyfile(SCRIPT, builder)

            commands = root / "commands"
            commands.mkdir()
            (commands / "dirname").symlink_to(Path(dirname).resolve())
            marker = root / "realpath-called"
            realpath = commands / "realpath"
            realpath.write_text('#!/bin/sh\n: > "$REALPATH_MARKER"\nexit 1\n')
            realpath.chmod(0o755)

            # realpath is the first external setup command on the default debug path.
            out = root / "build/android"
            result = subprocess.run(
                [str(Path(bash).resolve()), str(builder), "--fixture-unknown-option"],
                cwd=root,
                env={
                    "PATH": str(commands),
                    "HOME": str(root / "home"),
                    "ANDROID_HOME": str(root / "missing-sdk"),
                    "XG_SDL3_SOURCE": str(root / "missing-sdl"),
                    "XG_GRADLE": str(root / "missing-gradle"),
                    "REALPATH_MARKER": str(marker),
                },
                capture_output=True, text=True, timeout=TIMEOUT,
            )
            self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
            self.assertEqual(result.stderr, "build_android.sh: unknown option --fixture-unknown-option\n")
            self.assertEqual(result.stdout, "")
            self.assertFalse(marker.exists(), "builder reached realpath setup")
            self.assertFalse(out.exists(), "builder created its output directory")


class AndroidBuilder:
    """A temporary builder with a fixture NDK and prebuilt SDL3 for both ABIs."""

    def __init__(self, root: Path):
        self.root = root
        self.script = self.put("tools/build_android.sh", SCRIPT.read_text())
        self.put("build/pc/sources.cmake")
        self.put("sdl/CMakeLists.txt")
        sdk = "sdk/ndk/fixture"
        self.put(f"{sdk}/build/cmake/android.toolchain.cmake")
        llvm = f"{sdk}/toolchains/llvm/prebuilt/linux-x86_64"
        self.readelf = self.put(f"{llvm}/bin/llvm-readelf", "#!/bin/sh\nexit 1\n", executable=True)
        # Keep host binutils off PATH. Stand-ins in bin can override these links.
        commands = root / "commands"
        commands.mkdir()
        for name in ("bash", "cat", "cmp", "cp", "dirname", "grep", "ls", "mkdir", "mktemp", "mv", "python3",
                     "realpath", "rm", "rmdir", "touch"):
            (commands / name).symlink_to(shutil.which(name))
        self.put("bin/gcc", "#!/bin/sh\nexit 1\n", executable=True)
        for prefix in ("", "x86_64-pc-linux-gnu-", "aarch64-unknown-linux-gnu-"):
            for tool in ("ld", "objcopy"):
                self.put(f"bin/{prefix}{tool}", "#!/bin/sh\nexit 1\n", executable=True)
        for abi, arch in (("x86_64", "x86_64"), ("arm64-v8a", "aarch64")):
            self.put(f"{llvm}/sysroot/usr/lib/{arch}-linux-android/libc++_shared.so")
            sdl = f"build/android/sdl3-{abi}"
            self.put(f"{sdl}/lib/cmake/SDL3/SDL3Config.cmake")
            self.put(f"{sdl}/lib/libSDL3.so")
            self.put(f"{sdl}/.xg-stamp", f"source {root / 'sdl'}\n")
        self.env = {"PATH": f"{root / 'bin'}:{commands}", "HOME": str(root),
                    "ANDROID_HOME": str(root / "sdk"), "XG_NDK_VERSION": "fixture",
                    "XG_GRADLE": str(root / "gradle"), "XG_SDL3_SOURCE": str(root / "sdl"),
                    "XG_ANDROID_OUT": str(root / "build/android"), "XG_YIELD_JOBS": "2"}

    def put(self, name, text="", executable=False):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
        if executable:
            path.chmod(0o755)
        return path

    def run(self, *args, abis=("x86_64",), **env):
        abi_args = [arg for abi in abis for arg in ("--abi", abi)]
        return subprocess.run(["bash", str(self.script), *abi_args, *args], cwd=self.root,
                              env={**self.env, **env}, capture_output=True, text=True, timeout=30)


class NativeAudits(unittest.TestCase):
    def test_parallel_distribution_audits_gate_all_game_staging(self):
        for mode, failure in (("--release", ""), ("--release", "payload"), ("--release", "schema"),
                              ("--gpu-tests", ""), ("--gpu-tests=scene", ""), ("--gpu-tests=bench", "")):
            with self.subTest(mode=mode, failure=failure), tempfile.TemporaryDirectory(dir=ROOT) as tmp:
                root = Path(tmp)
                builder = AndroidBuilder(root)
                builder.put("gradle", "#!/bin/sh\nexit 92\n", executable=True)
                builder.put("bin/cmake", """\
#!/bin/sh
set -eu
if [ "$1" != --build ]; then
    while [ "$1" != -B ]; do shift; done
    mkdir -p "$2"
    echo "$@" > "$2/options"
    exit 0
fi
build=$2
shift 3
if [ "$1" = xenogears_game ]; then
    grep -q -- '-DXG_DIST=ON' "$build/options"
    region=${build##*-}
    touch "$build/libxenogears-$region.so" "$build/libxenogears-$region.xgschema" "$build/libxgloader.so" \
        "$build/libxgshaders.so"
else
    test ! -f "$build/libxgloader.so"
    grep -q -- '-DXG_DIST=OFF' "$build/options"
    grep -q -- '-DXG_TEST_HOOKS=ON' "$build/options"
    for test in "$@"; do touch "$build/$test"; done
fi
""", executable=True)
                builder.put("tools/payloadcheck.py", """\
import os
import sys
import time
from pathlib import Path

assert sys.argv[1] == "--dist"
if Path(sys.argv[-1]).name == "libxgshaders.so":
    sys.exit(0)
region = Path(sys.argv[-1]).stem.rsplit("-", 1)[1]
other = {"us": "jp", "jp": "us"}[region]
Path("payload-" + region).touch()
deadline = time.monotonic() + 5
while not Path("payload-" + other).exists():
    if time.monotonic() >= deadline:
        sys.exit("the other audit did not run concurrently")
    time.sleep(0.01)
if region == "jp" and os.environ["FIXTURE_FAILURE"] == "payload":
    sys.exit("fixture payload refusal")
""")
                builder.put("tools/state_schema.py", """\
import os
import sys
from pathlib import Path

assert sys.argv[-1] == "--portable"
region = Path(sys.argv[2]).stem.rsplit("-", 1)[1]
Path("schema-" + region).touch()
if region == "jp" and os.environ["FIXTURE_FAILURE"] == "schema":
    sys.exit("fixture schema refusal")
""")
                result = builder.run(mode, "--native-only", "--engine", "original", FIXTURE_FAILURE=failure)
                self.assertEqual(result.returncode, bool(failure), result.stdout + result.stderr)
                jni = root / "build/android/jniLibs/x86_64"
                staged = [p.name for p in jni.glob("libxgtest_*.so")]
                if mode == "--gpu-tests=scene":
                    self.assertEqual(staged, ["libxgtest_scenepairgputest.so"])
                elif mode == "--gpu-tests=bench":
                    self.assertEqual(staged, ["libxgtest_renderbench.so"])
                elif mode == "--gpu-tests":
                    self.assertIn("libxgtest_gputest.so", staged)
                    self.assertNotIn("libxgtest_scenepairgputest.so", staged)
                    self.assertNotIn("libxgtest_renderbench.so", staged)
                else:
                    self.assertEqual(staged, [])
                self.assertTrue((root / "schema-us").exists())
                self.assertEqual((root / "schema-jp").exists(), failure != "payload")
                if failure:
                    self.assertIn("fixture " + failure + " refusal", result.stdout)
                for region in ("us", "jp"):
                    self.assertEqual((root / f"build/android/jniLibs/x86_64/libxenogears-{region}.so").exists(),
                                     not failure)
                    schema = root / f"build/android/apk-assets/x86_64/schemas/x86_64/libxenogears-{region}.xgschema"
                    self.assertEqual(schema.exists(), not failure)


class AndroidBuild(unittest.TestCase):
    maxDiff = None

    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix="xg-android-staging-", dir=ROOT)
        self.addCleanup(tmp.cleanup)
        self.builder = builder = AndroidBuilder(Path(tmp.name))
        self.out = Path(builder.env["XG_ANDROID_OUT"])
        self.apks = self.out / "gradle/app/outputs/apk/release"
        self.held = self.out / "gradle/apk-held"
        self.x86 = self.apks / "app-x86_64-release.apk"
        self.arm = self.apks / "app-arm64-v8a-release.apk"
        # The APK glob visits arm64 first, opposite to the Gradle invocations.
        self.verify = [["state_schema.py", "--verify-apk", str(apk), "--portable"] for apk in (self.arm, self.x86)]
        for name in ("sdl/LICENSE.txt", "port/COPYING", "port/third_party/imgui/LICENSE.txt",
                     "port/third_party/libchdr/LICENSES.txt", "port/third_party/rcheevos/LICENSE",
                     "port/third_party/jukebox-font/LICENSE.txt", "port/third_party/llvm-libcxx/LICENSE.txt"):
            builder.put(name)
        dummy = str(builder.put("dummy.keystore"))
        builder.env.update(XG_ANDROID_KEYSTORE=dummy, XG_ANDROID_KEY_ALIAS=dummy,
                           XG_ANDROID_KEYSTORE_PASSWORD=dummy, XG_ANDROID_KEY_PASSWORD=dummy)
        logger = """\
#!/usr/bin/env python3
import json
import os
import sys
from pathlib import Path

def record(*args):
    with open("calls.jsonl", "a") as log:
        print(json.dumps([Path(sys.argv[0]).name, *args]), file=log)
"""
        log_args = logger + "record(*sys.argv[1:])\n"
        builder.put("tools/check_android_alignment.py", log_args)
        builder.put("sdk/build-tools/36.1.0/apksigner", log_args + """\
print("Verified using v2 scheme: true")
print("Signer certificate SHA-256 digest: fixture")
""", executable=True)
        builder.put("bin/cmake", """\
#!/usr/bin/env python3
import json
import os
import sys
from pathlib import Path

with open("cmake.jsonl", "a") as log:
    print(json.dumps(sys.argv[1:]), file=log)
if sys.argv[1] == "--build":
    sys.exit(0)
build = Path(sys.argv[sys.argv.index("-B") + 1])
build.mkdir(parents=True, exist_ok=True)
opts = dict(arg[2:].split("=", 1) for arg in sys.argv if arg.startswith("-D"))
mode = {("ON", "OFF"): "test", ("OFF", "ON"): "dist"}[opts["XG_UPDATER_TEST"], opts["XG_DIST"]]
mode += " " + opts["ANDROID_ABI"]
prefix = {"original": "", "enhanced": "enhanced-"}[opts["XG_ENGINE"]]
stem = "libxenogears-" + prefix + opts["XG_VERSION"].lower()
for name in (stem + ".so", stem + ".xgschema", "libxgloader.so", "libxgshaders.so"):
    other = " of another build" if (build.name, name) == (os.environ.get("OTHER_SHADERS"), "libxgshaders.so") else ""
    (build / name).write_text(mode + " " + name + other)
""", executable=True)
        builder.put("tools/payloadcheck.py", """\
import os
import sys
from pathlib import Path

image = Path(sys.argv[sys.argv.index("--exe") + 1])
if image.name == os.environ.get("FAIL_PAYLOAD"):
    sys.exit("fixture shader refusal")
assert ("--dist" in sys.argv) == image.read_text().startswith("dist ")
print("payload", image.name)
""")
        builder.put("tools/state_schema.py", log_args + """\
assert sys.argv[-1] == "--portable"
if sys.argv[1] == "--verify-apk":
    assert Path(sys.argv[2]).is_file()
    if Path(sys.argv[2]).name == os.environ.get("FAIL_APK"):
        sys.exit("fixture APK schema refusal")
else:
    schema = Path(sys.argv[sys.argv.index("--verify") + 1])
    assert schema == Path(sys.argv[sys.argv.index("--image") + 1]).with_suffix(".xgschema")
    assert schema.is_file()
    print("schema", schema.name)
    if schema.name == os.environ.get("FAIL_SCHEMA"):
        sys.exit("fixture schema refusal")
""")
        builder.put("gradle", logger + """\
def contents(folder):
    return {p.name: p.read_text() for p in folder.iterdir()}

props = dict(arg[5:].split("=", 1) for arg in sys.argv if arg.startswith("-Pxg."))
abi = props["abis"]
jni = Path(props["jniLibs"]) / abi
assets = Path(props["abiAssets"])
variant = {"assembleDebug": "debug", "assembleRelease": "release"}[sys.argv[-1]]
gradle = Path(props["buildRoot"])
apks = gradle / "app/outputs/apk" / variant
apks.mkdir(parents=True, exist_ok=True)
keys = ("abis", "abiAssets", "versionName", "versionCode", "idSuffix")
record({k: props[k] for k in keys if k in props}, sys.argv[-1],
       {str(p.relative_to(assets)): p.read_text() for p in assets.rglob("*.xgschema")},
       contents(apks), contents(gradle / "apk-held"))
schemas = assets / "schemas" / abi
Path("gradle-inputs.json").write_text(json.dumps({"jni": contents(jni), "schemas": contents(schemas)}))
if abi == os.environ.get("FAIL_GRADLE"):
    sys.exit("fixture Gradle refusal")
(apks / f"app-{abi}-{variant}.apk").write_text(os.environ.get("FIXTURE_RUN", "new") + " " + abi)
""", executable=True)


class GNUTools(AndroidBuild):
    def configure_games(self, *abis):
        log = self.builder.put("cmake.jsonl")
        result = self.builder.run("--native-only", "--engine", "original", "--region", "us", abis=abis)
        calls = [json.loads(line) for line in log.read_text().splitlines()]
        return result, [call for call in calls if call[:2] == ["-S", "port"]]

    def assert_missing_tool(self, abis, *missing):
        for name in missing:
            (self.builder.root / "bin" / name).unlink()
        result, games = self.configure_games(*abis)
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(games, [])
        self.assertIn(f"build_android.sh: {abis[-1]}: missing {' or '.join(missing)}", result.stderr)

    def test_missing_arm64_ld(self):
        self.assert_missing_tool(("arm64-v8a",), "aarch64-unknown-linux-gnu-ld")

    def test_missing_arm64_objcopy(self):
        self.assert_missing_tool(("arm64-v8a",), "aarch64-unknown-linux-gnu-objcopy")

    def test_missing_x86_64_ld(self):
        self.assert_missing_tool(("x86_64",), "x86_64-pc-linux-gnu-ld", "ld")

    def test_missing_x86_64_objcopy(self):
        self.assert_missing_tool(("x86_64",), "x86_64-pc-linux-gnu-objcopy", "objcopy")

    def test_missing_second_abi_tool(self):
        self.assert_missing_tool(("x86_64", "arm64-v8a"), "aarch64-unknown-linux-gnu-objcopy")

    def assert_tools(self, game, abi, prefix):
        tools = self.builder.root / "bin"
        self.assertIn(f"-DANDROID_ABI={abi}", game)
        self.assertIn(f"-DXG_LD={tools}/{prefix}ld", game)
        self.assertIn(f"-DXG_OBJCOPY={tools}/{prefix}objcopy", game)

    def test_prefixed_tools_preferred(self):
        result, games = self.configure_games("x86_64", "arm64-v8a")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(len(games), 2)
        self.assert_tools(games[0], "x86_64", "x86_64-pc-linux-gnu-")
        self.assert_tools(games[1], "arm64-v8a", "aarch64-unknown-linux-gnu-")

    def test_x86_64_native_fallback(self):
        for path in (self.builder.root / "bin").glob("*-linux-gnu-*"):
            path.unlink()
        result, games = self.configure_games("x86_64")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(len(games), 1)
        self.assert_tools(games[0], "x86_64", "")


class APKStaging(AndroidBuild):
    def test_reused_output_only_packs_selected_games(self):
        recorded = self.builder.root / "gradle-inputs.json"
        both = ("us", "jp", "enhanced-us", "enhanced-jp")
        for args, selected in (
            (("--updater-test",), both),
            (("--release", "--region", "us"), ("us", "enhanced-us")),
            (("--updater-test",), both),
            (("--release", "--region", "jp"), ("jp", "enhanced-jp")),
            (("--release", "--engine", "original"), ("us", "jp")),
            (("--release", "--engine", "enhanced"), ("enhanced-us", "enhanced-jp")),
        ):
            with self.subTest(args=args):
                recorded.unlink(missing_ok=True)
                result = self.builder.run(*args)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                mode = ("test" if "--updater-test" in args else "dist") + " x86_64"
                jni = {"libSDL3.so": "", "libc++_shared.so": "", "libxgloader.so": mode + " libxgloader.so",
                       "libxgshaders.so": mode + " libxgshaders.so"}
                self.assertEqual(result.stdout.splitlines().count("payload libxgshaders.so"), 1)
                schemas = {}
                for game in selected:
                    lib = f"libxenogears-{game}.so"
                    schema = f"libxenogears-{game}.xgschema"
                    self.assertIn("payload " + lib, result.stdout.splitlines())
                    self.assertIn("schema " + schema, result.stdout.splitlines())
                    jni[lib] = mode + " " + lib
                    schemas[schema] = mode + " " + schema
                self.assertEqual(json.loads(recorded.read_text()), {"jni": jni, "schemas": schemas})

        # A failed test build must leave no new game files among the staged distribution files.
        recorded.unlink(missing_ok=True)
        result = self.builder.run("--updater-test", FAIL_SCHEMA="libxenogears-enhanced-jp.xgschema")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("fixture schema refusal", result.stdout)
        self.assertFalse(recorded.exists(), "Gradle ran after a failed native audit")
        for folder in ("jniLibs/x86_64", "apk-assets/x86_64/schemas/x86_64"):
            for path in (self.builder.root / "build/android" / folder).glob("libxenogears-*"):
                self.assertEqual(path.read_text(), "dist x86_64 " + path.name)

    def test_shaders_checked_and_copied_once_per_abi(self):
        log = self.builder.put("shader-copies")
        self.builder.put("bin/cp", """#!/bin/sh
for arg do
    case "$arg" in */libxgshaders.so) echo "$arg" >> shader-copies ;; esac
done
exec commands/cp "$@"
""", executable=True)
        abis = ("x86_64", "arm64-v8a")
        result = self.builder.run("--native-only", abis=abis)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(result.stdout.splitlines().count("payload libxgshaders.so"), len(abis))
        self.assertCountEqual([Path(line).parent.name for line in log.read_text().splitlines()],
                              [abi + "-us" for abi in abis])

    def test_shader_audit_failure_stops_staging(self):
        result = self.builder.run("--release", FAIL_PAYLOAD="libxgshaders.so")
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertEqual((result.stderr + result.stdout).count("fixture shader refusal"), 1)
        # The common shader library is checked only after all four game libraries and their schemas.
        self.assertCountEqual([line for line in result.stdout.splitlines() if line.startswith("schema ")],
                              [f"schema libxenogears-{game}.xgschema" for game in ("us", "jp", "enhanced-us", "enhanced-jp")])
        self.assertFalse((self.builder.root / "gradle-inputs.json").exists())
        self.assertFalse(list((self.out / "jniLibs/x86_64").glob("libx*")))

    def test_game_libraries_with_different_shaders_are_not_packed(self):
        result = self.builder.run("--release", OTHER_SHADERS="x86_64-jp-enhanced")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("x86_64: the game libraries' builds made different shaders", result.stderr)
        self.assertFalse((self.builder.root / "gradle-inputs.json").exists(), "Gradle ran with one set of shaders")
        self.assertEqual(sorted(path.name for path in (self.out / "jniLibs/x86_64").glob("libxg*")), [])
        self.assertEqual(list((self.out / "jniLibs/x86_64").glob("libxenogears*")), [])

    def assemble_both(self, *args, run="new", properties=None, **env):
        log = self.builder.put("calls.jsonl")
        result = self.builder.run("--abi", "arm64-v8a", "--release", "--region", "us", "--engine", "original",
                                  *args, FIXTURE_RUN=run, **env)
        # Ignore only the parallel native audits. Keep the APK checks in invocation order.
        calls = [json.loads(line) for line in log.read_text().splitlines()]
        calls = [call for call in calls if call[:2] != ["state_schema.py", "--verify"]]
        expected = []
        for abi in ("x86_64", "arm64-v8a"):
            props = {"abis": abi, "abiAssets": str(self.out / "apk-assets" / abi), "idSuffix": "",
                     **(properties or {})}
            schemas = {f"schemas/{abi}/libxenogears-us.xgschema": f"dist {abi} libxenogears-us.xgschema"}
            held = {} if abi == "x86_64" else {self.x86.name: run + " x86_64"}
            expected.append(["gradle", props, "assembleRelease", schemas, {}, held])
        self.assertEqual(calls[:2], expected, result.stdout + result.stderr)
        return result, calls[2:]

    def assert_assembled(self, result, checks):
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual({p.name: p.read_text() for p in self.apks.glob("*.apk")},
                         {self.arm.name: "new arm64-v8a", self.x86.name: "new x86_64"})
        self.assertFalse(self.held.exists())
        self.assertEqual(checks, self.verify + [
            ["check_android_alignment.py", "--apk", str(self.arm), "--require-readelf", "--readelf",
             str(self.builder.readelf)],
            ["apksigner", "verify", "--verbose", "--print-certs", str(self.arm)],
            ["apksigner", "verify", "--verbose", "--print-certs", str(self.x86)],
        ])

    def test_per_abi_assembly_cleans_only_selected_variant(self):
        for abi in ("universal", "armeabi-v7a"):
            self.builder.put(self.apks / f"app-{abi}-release.apk", "stale")
        debug = self.builder.put(self.apks.parent / "debug/app-x86_64-debug.apk", "keep")
        result, checks = self.assemble_both(
            "--version-name", "1.2 beta", "--version-code", "42", "--id-suffix", ".fixture",
            properties={"versionName": "1.2 beta", "versionCode": "42", "idSuffix": ".fixture"})
        self.assert_assembled(result, checks)
        self.assertEqual(debug.read_text(), "keep")

    def test_failed_second_gradle_holds_first_apk_until_clean_retry(self):
        result, checks = self.assemble_both(run="failed", FAIL_GRADLE="arm64-v8a")
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("fixture Gradle refusal", result.stderr)
        self.assertEqual(checks, [])
        self.assertEqual(list(self.apks.glob("*.apk")), [])
        self.assertEqual({p.name: p.read_text() for p in self.held.glob("*.apk")}, {self.x86.name: "failed x86_64"})

        # Same output tree, no version properties on either attempt.
        self.assert_assembled(*self.assemble_both())

    def test_apk_schema_refusal_stops_all_later_checks(self):
        for count, apk in enumerate((self.arm, self.x86), 1):
            with self.subTest(apk=apk.name):
                result, checks = self.assemble_both(FAIL_APK=apk.name)
                self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
                self.assertIn(f"build_android.sh: {apk}: a game library without its state schema, "
                              "or one that does not describe it", result.stderr)
                self.assertEqual(checks, self.verify[:count])


class Snippets(BuilderSource):
    """The wiring's own lines, run by bash on fixture APKs (labelled so in their names)."""

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        missing = [n for n, v in (("clang", base.CLANG), ("ld.lld", base.LLD), ("llvm-readelf", base.READELF)) if not v]
        if missing:
            raise RuntimeError(f"{', '.join(missing)} not found: no linked fixture, so no result (not a pass)")
        func = FUNC_RE.search(cls.text)
        guard = GUARD_RE.search(cls.text)
        if not func or not guard:
            raise RuntimeError("missing enforcement: the build script has no check_alignment()/HAS_ARM64 "
                               "wiring to run on the fixtures (which were found)")
        cls.func, cls.guard = func.group(0), guard.group(0)
        cls._tmp = tempfile.TemporaryDirectory(prefix="xg-align-flow-")
        cls.tmp = Path(cls._tmp.name) / "fixture dir with spaces"
        cls.tmp.mkdir()
        good_a = base.link_so(cls.tmp / "libfix-a 16k.so", 16384, "a").read_bytes()
        good_b = base.link_so(cls.tmp / "libfix-b 16k.so", 16384, "b").read_bytes()
        bad_b = base.link_so(cls.tmp / "libfix-b 4k.so", 4096, "b").read_bytes()
        cls.aligned = base.make_apk(cls.tmp / "FIXTURE aligned.apk",
                                    {"lib/arm64-v8a/libfixa.so": good_a, "lib/arm64-v8a/libfixb.so": good_b})
        cls.unaligned = base.make_apk(cls.tmp / "FIXTURE unaligned.apk",
                                      {"lib/arm64-v8a/libfixa.so": good_a, "lib/arm64-v8a/libfixb4k.so": bad_b})
        cls.no_arm64 = base.make_apk(cls.tmp / "FIXTURE x86_64 only.apk",
                                     {"lib/x86_64/libfix.so": base.synthetic_so([0x4000], machine=62)})
        cls.garbage = cls.tmp / "FIXTURE not a zip.apk"
        cls.garbage.write_bytes(b"PK\x03\x04 truncated, not a zip")
        # The host's llvm-readelf where the NDK's would be, through a path with spaces.
        cls.readelf = cls.tmp / "ndk bin" / "llvm-readelf"
        cls.readelf.parent.mkdir()
        os.symlink(base.READELF, cls.readelf)

    @classmethod
    def tearDownClass(cls):
        cls._tmp.cleanup()

    def check(self, apk: Path, readelf: Path | None = None, cwd: Path = ROOT) -> subprocess.CompletedProcess:
        script = self.func + 'check_alignment "$1"\necho XG_FLOW_RETURNED\n'
        return run_bash(script, str(apk), cwd=cwd, PY=sys.executable, READELF=str(readelf or self.readelf))

    def refused(self, r: subprocess.CompletedProcess, apk: Path) -> str:
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
        self.assertNotIn("XG_FLOW_RETURNED", r.stdout)
        self.assertIn(f"build_android.sh: {apk}: arm64-v8a LOAD alignment below 16 KB", r.stderr)
        return r.stdout + r.stderr

    def test_aligned_passes(self):
        r = self.check(self.aligned)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("XG_FLOW_RETURNED", r.stdout)
        self.assertIn(f"cross-checking with {self.readelf} -lW", r.stdout)
        self.assertRegex(r.stdout, r"ok    lib/arm64-v8a/libfixa.so: \d+ LOAD, align 0x4000")
        self.assertRegex(r.stdout, r"ok    lib/arm64-v8a/libfixb.so: \d+ LOAD, align 0x4000")

    def test_unaligned_refused(self):
        out = self.refused(self.check(self.unaligned), self.unaligned)
        self.assertRegex(out, r"FAIL  lib/arm64-v8a/libfixb4k.so: LOAD alignment 0x1000.* below 0x4000")
        self.assertIn("ok    lib/arm64-v8a/libfixa.so", out)

    def test_missing_readelf_refused(self):
        out = self.refused(self.check(self.aligned, readelf=self.tmp / "no such ndk" / "llvm-readelf"), self.aligned)
        self.assertIn("failed", out)

    def test_missing_checker_refused(self):
        empty = self.tmp / "root without the checker"
        empty.mkdir(exist_ok=True)
        out = self.refused(self.check(self.aligned, cwd=empty), self.aligned)
        self.assertIn("check_android_alignment.py", out)

    def test_malformed_and_absent_refused(self):
        self.assertIn("not a readable APK", self.refused(self.check(self.garbage), self.garbage))
        absent = self.tmp / "FIXTURE absent.apk"
        self.assertIn("not a readable APK", self.refused(self.check(absent), absent))

    def test_no_arm64_library_refused(self):
        self.assertIn("no lib/arm64-v8a/*.so", self.refused(self.check(self.no_arm64), self.no_arm64))

    def test_abi_selection(self):
        for abis, want in [(["x86_64"], "0"), (["arm64-v8a"], "1"), (["x86_64", "arm64-v8a"], "1"),
                           (["arm64-v8a", "x86_64"], "1"), (["arm64-v8a-x"], "0")]:
            with self.subTest(abis):
                r = run_bash('ABIS=("$@")\n' + ABI_TEST + '\necho "$HAS_ARM64"\n', *abis)
                self.assertEqual((r.returncode, r.stdout.strip()), (0, want), r.stderr)

    def loop(self, variant: str, has_arm64: str, out: Path, abis: str = "x86_64 arm64-v8a"):
        script = self.func + 'ABIS=($XG_ABIS)\n' + self.guard + 'echo XG_FLOW_RETURNED\n'
        return run_bash(script, PY=sys.executable, READELF=str(self.readelf), OUT=str(out), VARIANT=variant,
                        HAS_ARM64=has_arm64, XG_ABIS=abis)

    def test_selected_variant_apk(self):
        out = self.tmp / "out dir"
        apks = out / "gradle/app/outputs/apk"
        for variant, src in (("release", self.aligned), ("debug", self.unaligned)):
            (apks / variant).mkdir(parents=True, exist_ok=True)
            shutil.copyfile(src, apks / variant / f"FIXTURE app-arm64-v8a-{variant}.apk")
            # The x86_64 APK beside it holds no arm64 library: it is not the check's.
            shutil.copyfile(self.no_arm64, apks / variant / f"FIXTURE app-x86_64-{variant}.apk")
        r = self.loop("release", "1", out)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn(f"{apks}/release/FIXTURE app-arm64-v8a-release.apk: ", r.stdout)
        self.assertNotIn("app-arm64-v8a-debug", r.stdout)
        self.assertNotIn("x86_64", r.stdout + r.stderr)
        r = self.loop("debug", "1", out)
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
        self.assertNotIn("XG_FLOW_RETURNED", r.stdout)
        self.assertIn("FIXTURE app-arm64-v8a-debug.apk: arm64-v8a LOAD alignment below 16 KB", r.stderr)
        # Every arm64 APK of the variant, not the first: a bad second one still fails.
        shutil.copyfile(self.unaligned, apks / "release" / "FIXTURE app-arm64-v8a-release-zz.apk")
        r = self.loop("release", "1", out)
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
        self.assertIn("FIXTURE app-arm64-v8a-release-zz.apk: arm64-v8a LOAD alignment", r.stderr)

    def test_no_apk_is_no_success(self):
        out = self.tmp / "out without apk"
        (out / "gradle/app/outputs/apk/release").mkdir(parents=True, exist_ok=True)
        r = self.loop("release", "1", out)
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
        self.assertIn("not a readable APK", r.stdout)

    def test_x86_64_only_is_said(self):
        r = self.loop("debug", "0", self.tmp / "unused", abis="x86_64")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("no arm64-v8a in --abi (x86_64): the 16 KB LOAD check is not run; no APK is for arm64", r.stderr)
        self.assertNotIn("cross-checking", r.stdout)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--ver", choices=("us", "jp"), default="us", help="a label: the wiring is the same for both")
    ap.add_argument("--script", type=Path, default=SCRIPT,
                    help="source for alignment wiring checks and snippet runs (other tests use the checked-in builder)")
    args, rest = ap.parse_known_args()
    print(f"[{args.ver}] {args.script}: alignment wiring, fixture APKs only (no Android build)")
    BuilderSource.script = args.script
    prog = unittest.main(argv=[sys.argv[0], *rest], exit=False)
    return 0 if prog.result.wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
