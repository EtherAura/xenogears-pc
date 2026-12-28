#!/usr/bin/env python3
"""Run the refresh mode picker with a JDK and check the activity's display callbacks.

With the Android SDK and SDL sources, compile all the app's Java together as well.

    python tools/test_android_java.py [--sdk DIR] [--sdl-java DIR]
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
APP = ROOT / "port/android/app/src"
PACKAGE = "io.github.etheraura.xgport"
MAIN = APP / "main/java" / PACKAGE.replace(".", "/")
SDL = "build/android/src/SDL3-*/android-project/app/src/main/java/org/libsdl/app"

DRIVER = """package io.github.etheraura.xgport;
public final class Driver {
    private static final int W = 1920, H = 1080;

    private static void check(int expected, int[] ids, int[] widths, int[] heights, float... rates) {
        int id = RefreshMode.pick(W, H, ids, widths, heights, rates);
        if (id != expected) {
            throw new AssertionError(java.util.Arrays.toString(rates) + " expected " + expected + ", got " + id);
        }
    }

    public static void main(String[] args) {
        int[] ids = {7, 13}, widths = {W, W}, heights = {H, H};
        check(25, new int[]{7, 13, 25}, new int[]{W, W, W}, new int[]{H, H, H}, 120f, 90f, 60f);
        check(13, ids, widths, heights, 59.94f, 60f);
        check(7, ids, widths, heights, 60f, 59.94f);
        check(13, ids, widths, heights, 59.8f, 60.1f);
        check(7, ids, widths, heights, 59.94f, 90f);
        check(13, ids, new int[]{1280, W}, heights, 60f, 59.94f);
        check(0, ids, new int[]{1280, W}, new int[]{H, 720}, 60f, 60f);
        check(0, ids, widths, heights, 50f, 90f);
        check(0, ids, widths, heights, 59.7f, 60.3f);
        check(0, new int[0], new int[0], new int[0]);
        check(0, new int[]{7}, new int[]{W}, new int[]{H}, 120f);
    }
}
"""


def java_code(path: Path) -> str:
    """Ignore comments and literals when looking for calls, braces and resource names."""
    return re.sub(r"""//[^\n]*|/\*.*?\*/|"(?:[^"\\]|\\.)*"|'(?:[^'\\]|\\.)*'""",
                  " ", path.read_text(encoding="utf-8"), flags=re.S)


def method(code: str, name: str) -> str:
    signature = re.search(rf"\bvoid\s+{name}\s*\([^)]*\)\s*{{", code)
    if not signature:
        raise AssertionError(f"missing {name} in XgActivity")
    depth = 1
    for i in range(signature.end(), len(code)):
        if code[i] == "{":
            depth += 1
        elif code[i] == "}":
            depth -= 1
            if depth == 0:
                return code[signature.end():i]
    raise AssertionError(f"unclosed {name} in XgActivity")


def check_activity() -> None:
    code = java_code(MAIN / "XgActivity.java")
    for name in ("onCreate", "onConfigurationChanged", "onDisplayChanged", "onStart"):
        if not re.search(r"\brequestGameRefreshRate\s*\(\s*\)\s*;", method(code, name)):
            raise AssertionError(f"{name} must call requestGameRefreshRate")
    listener = re.search(r"\bregisterDisplayListener\s*\(\s*(\w+)\s*,", method(code, "onStart"))
    if not listener:
        raise AssertionError("onStart must register a display listener")
    if not re.search(rf"\bunregisterDisplayListener\s*\(\s*{listener[1]}\s*\)", method(code, "onStop")):
        raise AssertionError(f"onStop must unregister {listener[1]}")


def write_resources(sources: list[Path], path: Path) -> None:
    """Stand in for Gradle's R. The SDK supplies android.R."""
    resources: dict[str, set[str]] = {}
    for source in sources:
        for kind, name in re.findall(r"(?<!android\.)\bR\.(\w+)\.(\w+)", java_code(source)):
            resources.setdefault(kind, set()).add(name)
    lines = [f"package {PACKAGE};", "public final class R {"]
    value = 1
    for kind, names in sorted(resources.items()):
        lines.append(f"    public static final class {kind} {{")
        for name in sorted(names):
            lines.append(f"        public static final int {name} = {value};")
            value += 1
        lines.append("    }")
    lines.append("}")
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def compile_app(out: Path, sdk: Path | None, sdl_java: Path | None) -> None:
    # Use just one SDL source tree if several versions were built.
    folders = [sdl_java] if sdl_java else sorted(ROOT.glob(SDL), reverse=True)
    for folder in folders:
        sdl = sorted(folder.rglob("*.java"))
        if sdl:
            break
    else:
        print("test_android_java: app compile skipped (missing SDL Java sources, see --sdl-java)")
        return
    if sdk is None:
        sdk = Path(os.environ.get("ANDROID_HOME") or Path.home() / "Android/sdk")
    jar = sdk / "platforms/android-36/android.jar"
    if not jar.is_file():
        print("test_android_java: app compile skipped (missing Android SDK platform 36, see --sdk)")
        return

    app = sorted(APP.rglob("*.java"))
    resource = out / "R.java"
    write_resources(app, resource)
    subprocess.run(["javac", "-encoding", "UTF-8", "-cp", jar, "-d", out, *app, *sdl, resource], check=True)
    print("test_android_java: app compiled with SDL and Android SDK platform 36")


def available(tool: str) -> bool:
    # A system launcher can still be on PATH when its JDK is missing.
    return bool(shutil.which(tool)) and subprocess.run([tool, "-version"], capture_output=True).returncode == 0


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--sdk", type=Path, metavar="DIR", help="Android SDK (default ANDROID_HOME or ~/Android/sdk)")
    parser.add_argument("--sdl-java", type=Path, metavar="DIR", help="SDL's org/libsdl/app Java source folder")
    args = parser.parse_args()
    check_activity()
    print("test_android_java: display callbacks passed")
    unavailable = [tool for tool in ("javac", "java") if not available(tool)]
    if unavailable:
        print(f"test_android_java: skipped: {', '.join(unavailable)} unavailable for RefreshMode and app compile")
        return

    with tempfile.TemporaryDirectory(dir=ROOT) as folder:
        out = Path(folder)
        driver = out / "Driver.java"
        driver.write_text(DRIVER, encoding="utf-8")
        subprocess.run(["javac", "-encoding", "UTF-8", "-d", out, MAIN / "RefreshMode.java", driver], check=True)
        subprocess.run(["java", "-cp", out, PACKAGE + ".Driver"], check=True)
        print("test_android_java: RefreshMode passed")
        compile_app(out, args.sdk, args.sdl_java)


if __name__ == "__main__":
    main()
